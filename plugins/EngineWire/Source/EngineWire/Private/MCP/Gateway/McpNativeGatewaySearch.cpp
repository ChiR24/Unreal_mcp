// McpNativeGatewaySearch.cpp — see header for the cross-surface contract.

#include "MCP/Gateway/McpNativeGatewaySearch.h"
#include "MCP/Gateway/Availability/McpCapabilitySwitches.h"
#include "MCP/Gateway/Search/McpSearchMember.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Domains/Scripts/McpRecipes.h"
#include "MCP/Gateway/McpNativeGatewayCanonicalJson.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayCatalog.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"
#include "MCP/Gateway/McpNativeGatewaySearchMatch.h"
#include "MCP/Gateway/Search/McpSearchSupport.h"
#include "MCP/Gateway/Search/McpSearchCamelCase.h"
#include "MCP/Gateway/Search/Dense/McpDenseSearch.h"
#include "MCP/Gateway/Search/McpSearchIntent.h"
#include "MCP/Gateway/Search/McpSearchIntentFamilies.h"
#include "MCP/Gateway/Search/McpSearchPlanners.h"
#include "MCP/Gateway/Search/McpSearchRerank.h"
#include "MCP/Gateway/Search/McpSearchTypos.h"
#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Execute/Request/McpFoldVariantRules.h"

namespace
{
struct FScoredRecord
{
	const FMcpCapabilityRecord* Record = nullptr;
	int32 Score = 0;
};

}

TSharedPtr<FJsonObject> McpGatewayCatalogUnavailable(
	const FString& Operation, const FMcpCapabilityStore& Store)
{
	TSharedPtr<FJsonObject> Error = GatewayError(Operation, TEXT("CAPABILITY_CATALOG_UNAVAILABLE"),
		FString::Printf(
			TEXT("The generated capability catalog failed to load (%s): %s. Discovery is unavailable until the plugin is rebuilt from a valid canonical registry."),
			McpCapabilityStoreStatusToken(Store.GetStatus()), *Store.GetStatusDetail()));
	Error->SetStringField(TEXT("status"), McpCapabilityStoreStatusToken(Store.GetStatus()));
	return Error;
}

TSharedPtr<FJsonObject> McpGatewaySearchCapabilities(
	const FMcpDiscoveryQuery& Input, const FMcpCapabilityStore& Store,
	FMcpToolEnabledPredicate IsToolEnabled)
{
	if (!Store.IsReady()) return McpGatewayCatalogUnavailable(TEXT("search"), Store);

	// A search is a few words; past this the query is cut (before the typo pass as well), so a 5 MB one cannot keep a
	// socket worker busy ranking every record against a million words.
	constexpr int32 McpSearchMaxQueryChars = 512;
	// A word no record could match is a typo of the nearest catalog word (Search/McpSearchTypos.cpp): "spwan actor".
	// CamelCase is split first, while the case is still there (Search/McpSearchCamelCase.h): "create GameplayEffect" is
	// "create gameplay effect".
	TArray<FMcpQueryCorrection> Corrections;
	const FString Query = McpCorrectQuery(
		McpSplitCamelCase(Input.Query.Left(McpSearchMaxQueryChars).TrimStartAndEnd()).ToLower(), Store, Corrections);
	const int32 Limit = FMath::Clamp(Input.Limit, 1, McpSearchMaxLimit);
	int32 Offset = FMath::Max(0, Input.Offset);
	const FString& Revision = Store.GetCatalogRevision();

	// Every filter is checked before ranking, case-sensitively.
	if (Input.bHasDomain && !McpSearchSupport::HasExactly(Store.GetDomains(), Input.Domain))
	{
		return McpSearchSupport::GuidedFilterError(TEXT("UNKNOWN_DOMAIN"),
			FString::Printf(TEXT("Unknown domain '%s'. Call describe with no selector to list domains."), *Input.Domain),
			TEXT("domain"), Input.Domain, Store.GetDomains(), FString());
	}
	if (Input.bHasFamily)
	{
		// The families of the domain filter when there is one.
		TArray<const FMcpCapabilityRecord*> InScope;
		for (const FMcpCapabilityRecord& Record : Store.GetRecords())
		{
			if (!Input.bHasDomain || Record.Domain.Equals(Input.Domain, ESearchCase::CaseSensitive)) InScope.Add(&Record);
		}
		const TArray<FString> Families = McpDistinctSorted(InScope, [](const FMcpCapabilityRecord& R) -> FString { return R.Family; });
		if (!McpSearchSupport::HasExactly(Families, Input.Family))
		{
			return McpSearchSupport::GuidedFilterError(TEXT("UNKNOWN_FAMILY"),
				FString::Printf(TEXT("Unknown family '%s'. Call describe on the domain to list its families."), *Input.Family),
				TEXT("family"), Input.Family, Families, Input.bHasDomain ? Input.Domain : FString());
		}
	}
	if (Input.bHasTool && !McpSearchSupport::HasExactly(Store.GetParents(), Input.Tool))
	{
		return McpSearchSupport::GuidedFilterError(TEXT("UNKNOWN_TOOL"),
			FString::Printf(TEXT("Unknown tool '%s'. Call search without a tool filter to browse capabilities."), *Input.Tool),
			TEXT("tool"), Input.Tool, Store.GetParents(), FString());
	}
	if (Input.bHasEffect)
	{
		TArray<const FMcpCapabilityRecord*> All;
		for (const FMcpCapabilityRecord& Record : Store.GetRecords()) All.Add(&Record);
		const TArray<FString> Effects = McpDistinctSorted(All, [](const FMcpCapabilityRecord& R) -> FString { return R.Effect; });
		if (!McpSearchSupport::HasExactly(Effects, Input.Effect))
		{
			return McpSearchSupport::GuidedFilterError(TEXT("UNKNOWN_EFFECT"),
				FString::Printf(TEXT("Unknown effect '%s'. Declared effects: %s."), *Input.Effect, *FString::Join(Effects, TEXT(", "))),
				TEXT("effect"), Input.Effect, Effects, FString());
		}
	}

	if (Input.bHasIntent && !McpFindIntentFamily(Input.Intent))
	{
		TArray<FString> Intents;
		for (const FMcpIntentFamily& Family : McpIntentFamilies()) Intents.Add(Family.Id);
		return McpSearchSupport::GuidedFilterError(TEXT("UNKNOWN_INTENT"),
			FString::Printf(TEXT("Unknown intent '%s'. The intent families: %s."), *Input.Intent, *FString::Join(Intents, TEXT(", "))),
			TEXT("intent"), Input.Intent, Intents, FString());
	}

	if (Input.bHasCursor && !McpSearchSupport::DecodeCursor(Input.Cursor, Offset))
	{
		TSharedPtr<FJsonObject> Error = GatewayError(TEXT("search"), TEXT("INVALID_CURSOR"),
			TEXT("cursor is not a gateway search cursor. Re-run search without a cursor."));
		Error->SetObjectField(TEXT("nextCall"), GatewayBuildNextCall(TEXT("search"), FString(), FString(), FString()));
		return Error;
	}

	// An exact capability (or a unique alias) or an exact tool + action pair is that one record; an action alone matches
	// either name a caller can mean, the bridge verb or a declared pair.
	const FMcpCanonicalRecordIndex& Canonical = FMcpCanonicalRecordIndex::Get();
	const bool bExact = Input.bHasCapability || (Input.bHasTool && Input.bHasAction);
	FString ExactId;
	if (Input.bHasCapability)
	{
		ExactId = Input.Capability;
		FString AliasTarget;
		if (!Canonical.FindById(ExactId) && Canonical.ResolveAlias(Input.Capability, AliasTarget) == EMcpAliasResolution::Unique) ExactId = AliasTarget;
	}
	else if (bExact)
	{
		const FMcpCapabilityRecord* Legacy = Canonical.FindByLegacy(Input.Tool, Input.Action);
		ExactId = Legacy ? Legacy->Id : FString();
	}

	// Query words are ASCII alphanumeric runs (McpSearchWords); matching is
	// word-level.
	TArray<FString> AllWords;
	McpSearchWords(Query, AllWords);
	TArray<FString> ContentWords;
	McpSearchContentWords(AllWords, ContentWords);

	TArray<FScoredRecord> Scored;
	TArray<FMcpRerankCandidate> Candidates;
	const TArray<FMcpCapabilityRecord>& Records = Store.GetRecords();
	for (int32 RecordIndex = 0; RecordIndex < Records.Num(); ++RecordIndex)
	{
		const FMcpCapabilityRecord& Record = Records[RecordIndex];
		if (bExact)
		{
			if (!Record.Id.Equals(ExactId, ESearchCase::CaseSensitive)) continue;
		}
		// A record of an opt-in integration that is off is not in the catalog; an exact lookup still says how to turn it on.
		else if (!McpIsListed(Record)
			|| (Input.bHasDomain && !Record.Domain.Equals(Input.Domain, ESearchCase::CaseSensitive))
			|| (Input.bHasFamily && !Record.Family.Equals(Input.Family, ESearchCase::CaseSensitive))
			|| (Input.bHasTool && !Record.Parent.Equals(Input.Tool, ESearchCase::CaseSensitive))
			|| (Input.bHasEffect && !Record.Effect.Equals(Input.Effect, ESearchCase::CaseSensitive))
			|| (Input.bHasIntent && !Record.Intent.Equals(Input.Intent, ESearchCase::CaseSensitive))
			|| (Input.bHasAction && !Record.DispatchAction.Equals(Input.Action, ESearchCase::CaseSensitive)
				&& !Record.LegacyPairs.ContainsByPredicate([&Input](const FMcpLegacyPair& Pair) { return Pair.Action.Equals(Input.Action, ESearchCase::CaseSensitive); })))
		{
			continue;
		}

		// Every in-scope record is a candidate; ranking keeps those a match rule fired on or BM25 scored.
		Candidates.AddDefaulted_GetRef().Record = RecordIndex;
	}
	const bool bHybrid = !Query.IsEmpty() && McpSearchRankCandidates(Store, Query, AllWords, ContentWords, Candidates);
	for (const FMcpRerankCandidate& Candidate : Candidates)
	{
		FScoredRecord Entry;
		Entry.Record = &Records[Candidate.Record];
		Entry.Score = Candidate.Score;
		Scored.Add(MoveTemp(Entry));
	}

	// Strict total order: unique ids make the result independent of TArray::Sort
	// being an unstable introsort.
	Scored.Sort([](const FScoredRecord& L, const FScoredRecord& R)
	{
		if (L.Score != R.Score) return L.Score > R.Score;
		return L.Record->Id.Compare(R.Record->Id, ESearchCase::CaseSensitive) < 0;
	});

	// A clear first hit that needs no consent carries its signature and the execute call, so a caller can skip
	// describe; consent still needs describe's grant.
	FString TopConsent;
	const bool bConfident = !Query.IsEmpty() && Offset == 0 && Scored.Num() > 0 && Scored[0].Score > 0 &&
		(Scored.Num() == 1 || Scored[1].Score * 100 <= Scored[0].Score * (bHybrid ? McpSearchHybridConfidentRatioPercent : McpSearchConfidentRatioPercent)) &&
		Scored[0].Record->Policy.IsValid() && Scored[0].Record->Policy->TryGetStringField(TEXT("consent"), TopConsent) &&
		TopConsent.Equals(TEXT("none"), ESearchCase::CaseSensitive) && IsToolEnabled(Scored[0].Record->Parent) &&
		McpRunsOnThisEngine(*Scored[0].Record);

	const int32 Total = Scored.Num();
	TArray<TSharedPtr<FJsonValue>> Results;
	const int32 Budget = Input.MaxBytes > 0 ? FMath::Clamp(Input.MaxBytes, 512, 262144) : McpMaxResultBytes;
	int32 Bytes = 0;
	bool bTruncated = false;
	bool bBudgetExceeded = false;
	bool bSigned = false, bRelevance = false, bPlanners = false;
	TSet<FString> Shown;
	TArray<const FMcpCapabilityRecord*> Ranked;
	TArray<int32> Scores;
	for (const FScoredRecord& Entry : Scored) { Ranked.Add(Entry.Record); Scores.Add(Entry.Score); }
	for (int32 Index = Offset; Index < Total && Results.Num() < Limit; ++Index)
	{
		// A first page of a query ends where a row scores under McpSearchKeepRatioPercent of the top one (3 rows at least);
		// nextCursor reads on, so nothing is lost.
		bRelevance = !Query.IsEmpty() && Offset == 0 && Results.Num() >= 3 && Scored[Index].Score * 100 < Scored[0].Score * McpSearchKeepRatioPercent;
		if (bRelevance) break;
		const FMcpCapabilityRecord& Record = *Scored[Index].Record;
		const TSharedPtr<FJsonObject> View = McpSearchRow(Record, IsToolEnabled(Record.Parent));
		const FString Member = McpRequestedMember(Record, ContentWords, &McpSearchGenericWords(Store)); // the one member of a family the request names
		McpPointRowAtMember(*View, Record, Member);
		// A step an engine plans as part of a whole job names that engine, unless the page already listed it.
		if (!Query.IsEmpty()) McpSearchPlanners::AddToRow(*View, Record, Store, Query, Ranked, Shown);
		if (Index == 0 && bConfident)
		{
			View->SetStringField(TEXT("summary"), Record.Summary); // the row a model may execute from keeps its whole summary
			View->SetObjectField(TEXT("signature"), McpSearchSignature(Record, Member));
			// The execute call describe hands over (CapabilityContract in McpNativeGatewayDescribe.cpp).
			const TSharedPtr<FJsonObject> Execute = GatewayBuildNextCall(
				TEXT("execute"), Record.Parent, McpCapabilityPublicAction(Record), FString());
			Execute->SetStringField(TEXT("capability"), Record.Id);
			Execute->SetObjectField(TEXT("params"), MakeShared<FJsonObject>());
			if (!Member.IsEmpty()) Execute->GetObjectField(TEXT("params"))->SetStringField(Record.DispatchBySelector, Member);
			View->SetObjectField(TEXT("executeCall"), Execute);
		}
		int32 Size = 0;
		bool bRendered = McpSearchSupport::RenderedLength(View, Size);
		// A row gives up the engines it names, its signature and the rest of its summary before the page ends without it; one no row
		// fits says so.
		if (bRendered && Bytes + Size > Budget)
		{
			for (const TCHAR* Spare : {TEXT("planners"), TEXT("morePlanners"), TEXT("signature"), TEXT("executeCall")}) View->RemoveField(Spare);
			View->SetStringField(TEXT("summary"), McpOneLineSummary(Record.Summary));
			bRendered = McpSearchSupport::RenderedLength(View, Size);
		}
		if (!bRendered)
		{
			return GatewayError(TEXT("search"), TEXT("CAPABILITY_RENDER_FAILED"),
				FString::Printf(TEXT("Capability '%s' could not be rendered deterministically."), *Record.Id));
		}
		if (Bytes + Size > Budget)
		{
			bTruncated = true;
			bBudgetExceeded = Results.Num() == 0;
			break;
		}
		Bytes += Size;
		bSigned = bSigned || View->HasField(TEXT("signature"));
		bPlanners = bPlanners || View->HasField(TEXT("planners"));
		Shown.Add(Record.Id);
		Results.Add(MakeShared<FJsonValueObject>(View));
	}

	const bool bHasMore = Offset + Results.Num() < Total;
	auto Out = MakeShared<FJsonObject>();
	Out->SetBoolField(TEXT("success"), true);
	Out->SetStringField(TEXT("operation"), TEXT("search"));
	Out->SetStringField(TEXT("catalogRevision"), Revision);
	Out->SetStringField(TEXT("query"), Input.Query);
	Out->SetObjectField(TEXT("filters"), McpSearchFilters(Input));
	Out->SetArrayField(TEXT("results"), Results);
	Out->SetNumberField(TEXT("total"), Total);
	Out->SetNumberField(TEXT("offset"), Offset);
	Out->SetNumberField(TEXT("limit"), Limit);
	Out->SetNumberField(TEXT("maxBytes"), Budget);
	Out->SetBoolField(TEXT("hasMore"), bHasMore);
	Out->SetStringField(TEXT("truncationReason"),
		bTruncated ? TEXT("byte-budget") : bRelevance ? TEXT("relevance") : (bHasMore ? TEXT("limit") : TEXT("none")));
	Out->SetStringField(TEXT("message"), bSigned
		? TEXT("The first result carries signature and executeCall: fill params from the signature and send executeCall, or describe it first for the full contract.")
		: TEXT("Results are compact. Call describe with an exact capability before execute."));
	if (bPlanners) McpSearchPlanners::NoteInMessage(*Out);
	// Whether meaning ranked the page too (Search/Dense/McpDenseSearch.h): lexical alone while the encoder warms or failed.
	FString DenseDetail;
	const McpDenseSearch::EState Dense = McpDenseSearch::GetState(&DenseDetail);
	// A ranked page says how it was ranked; the encoder can come ready while it ranks.
	const bool bHybridPage = Query.IsEmpty() ? Dense == McpDenseSearch::EState::Ready : bHybrid;
	Out->SetStringField(TEXT("ranking"), bHybridPage ? TEXT("hybrid") : TEXT("lexical"));
	if (Dense != McpDenseSearch::EState::Ready && !DenseDetail.IsEmpty()) Out->SetStringField(TEXT("rankingDetail"), DenseDetail);
	if (bHasMore && !bBudgetExceeded) Out->SetStringField(TEXT("nextCursor"), FString::Printf(TEXT("c:%d"), Offset + Results.Num()));
	// Not even one row fits: a cursor would name the page just read, so the reply says the one thing that helps.
	if (bBudgetExceeded)
	{
		Out->SetBoolField(TEXT("budgetExceeded"), true);
		Out->SetStringField(TEXT("message"), FString::Printf(
			TEXT("No result fits maxBytes=%d. Raise maxBytes and retry; this page cannot advance at the current budget."), Budget));
	}
	if (!Query.IsEmpty() && !Input.bHasIntent && Offset == 0 && Total > 0) Out->SetArrayField(TEXT("intents"), McpSearchIntentGroups(Ranked, Scores));
	if (Results.Num() == 0 && Total == 0) McpSearchEmptyAdvice(*Out, Input.Query);
	// Saved recipes (system_control save_recipe) the request names, on an unfiltered first page (McpRecipesSearch.cpp).
	// They are project data, so only for a caller list_recipes would answer (Read scope or Admin).
	const bool bFiltered = bExact || Input.bHasDomain || Input.bHasFamily || Input.bHasTool || Input.bHasAction || Input.bHasEffect || Input.bHasIntent;
	const TArray<TSharedPtr<FJsonValue>> Recipes = !Input.bMayReadProject || bFiltered || Offset > 0 ? TArray<TSharedPtr<FJsonValue>>() : McpRecipes::SearchRows(ContentWords, 3);
	if (Recipes.Num() > 0) Out->SetArrayField(TEXT("recipes"), Recipes);
	if (Input.Coercions.Num() > 0) Out->SetArrayField(TEXT("coercions"), Input.Coercions);
	McpNoteCorrections(Out, Corrections);
	return Out;
}

void McpWarmSearch()
{
	McpDenseSearch::Warm(FMcpCapabilityStore::Get(), []()
	{
		FMcpDiscoveryQuery First;
		First.Query = TEXT("spawn actor");
		McpGatewaySearchCapabilities(First, FMcpCapabilityStore::Get(), [](const FString&) { return true; });
	});
}
