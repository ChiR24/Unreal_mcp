#include "MCP/Gateway/Search/McpSearchPlanners.h"

#include "Algo/BinarySearch.h"
#include "Dom/JsonObject.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayCatalog.h"
#include "MCP/Gateway/Search/Dense/McpDenseSearch.h"

DEFINE_LOG_CATEGORY_STATIC(LogMcpSearchPlanners, Log, All);

namespace McpSearchPlanners
{
// Each record's PlannedBy from the others' composes. The generator checks the built-in links; a link an extension
// record names to a capability the store does not hold, to itself or to a read, is dropped with a warning.
void Link(TArray<FMcpCapabilityRecord>& Records)
{
	TMap<FString, int32> ById;
	for (int32 At = 0; At < Records.Num(); ++At) ById.Add(Records[At].Id, At);
	for (FMcpCapabilityRecord& Planner : Records)
	{
		TArray<FString> Kept;
		for (const FString& Id : Planner.Composes)
		{
			const int32* At = ById.Find(Id);
			if (!At || Id == Planner.Id || Records[*At].Effect == TEXT("read"))
			{
				UE_LOG(LogMcpSearchPlanners, Warning, TEXT("Record '%s' composes '%s', which is %s; the link is dropped."),
					*Planner.Id, *Id, !At ? TEXT("no capability") : Id == Planner.Id ? TEXT("itself") : TEXT("a read"));
				continue;
			}
			Kept.AddUnique(Id);
		}
		Planner.Composes = MoveTemp(Kept);
	}
	for (const FMcpCapabilityRecord& Planner : Records)
	{
		for (const FString& Id : Planner.Composes) Records[ById[Id]].PlannedBy.Add(Planner.Id);
	}
}

FString Does(const FMcpCapabilityRecord& Planner)
{
	constexpr int32 MaxChars = 160;
	const FString& Summary = Planner.Summary;
	int32 End = Summary.Len();
	for (const TCHAR* Stop : {TEXT(". "), TEXT(": "), TEXT("; ")})
	{
		const int32 At = Summary.Find(Stop, ESearchCase::CaseSensitive);
		if (At != INDEX_NONE && At < End) End = At;
	}
	if (End > MaxChars)
	{
		End = MaxChars;
		while (End > 0 && Summary[End] != TEXT(' ')) --End;
		if (End == 0) End = MaxChars;
		return Summary.Left(End) + TEXT("...");
	}
	FString Out = Summary.Left(End);
	if (Out.EndsWith(TEXT("."))) Out.LeftChopInline(1);
	return Out;
}

TArray<TSharedPtr<FJsonValue>> Rows(const FMcpCapabilityRecord& Record, const FMcpCapabilityStore& Store,
	const FString& Query, int32 Max, const TSet<FString>& Skip, const TMap<FString, int32>* Rank)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	if (Record.PlannedBy.Num() == 0) return Out;
	const TArray<FMcpCapabilityRecord>& Records = Store.GetRecords();
	struct FPlanner
	{
		const FMcpCapabilityRecord* Record = nullptr;
		float Cosine = 0.f;
		int32 Place = MAX_int32;
	};
	TArray<FPlanner> Planners;
	for (const FString& Id : Record.PlannedBy)
	{
		if (Skip.Contains(Id)) continue;
		// Records are sorted by id (FMcpCapabilityStore::FromShards).
		const int32 At = Algo::BinarySearchBy(Records, Id, [](const FMcpCapabilityRecord& R) -> const FString& { return R.Id; },
			[](const FString& L, const FString& R) { return L.Compare(R, ESearchCase::CaseSensitive) < 0; });
		if (At == INDEX_NONE || !McpRunsOnThisEngine(Records[At])) continue;
		const int32* Place = Rank ? Rank->Find(Id) : nullptr;
		Planners.Add({&Records[At], 0.f, Place ? *Place : MAX_int32});
	}
	TArray<float> Cosines;
	if (!Query.IsEmpty() && Planners.Num() > 1 && McpDenseSearch::Similarities(Query, Records, Cosines))
	{
		for (FPlanner& Planner : Planners) Planner.Cosine = Cosines[Planner.Record - Records.GetData()];
	}
	Planners.StableSort([](const FPlanner& L, const FPlanner& R)
	{
		return L.Place != R.Place ? L.Place < R.Place : L.Cosine > R.Cosine;
	});
	for (const FPlanner& Planner : Planners)
	{
		if (Max > 0 && Out.Num() >= Max) break;
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("capability"), Planner.Record->Id);
		Row->SetStringField(TEXT("does"), Does(*Planner.Record));
		Out.Add(MakeShared<FJsonValueObject>(Row));
	}
	return Out;
}

bool AddToRow(FJsonObject& Row, const FMcpCapabilityRecord& Record, const FMcpCapabilityStore& Store, const FString& Query,
	const TArray<const FMcpCapabilityRecord*>& Ranked, const TSet<FString>& Shown)
{
	if (Record.PlannedBy.Num() == 0) return false;
	TMap<FString, int32> Rank;
	for (int32 Place = 0; Place < Ranked.Num(); ++Place)
	{
		if (Record.PlannedBy.Contains(Ranked[Place]->Id)) Rank.Add(Ranked[Place]->Id, Place);
	}
	TArray<TSharedPtr<FJsonValue>> Planners = Rows(Record, Store, Query, 0, Shown, &Rank);
	if (Planners.Num() > MaxPerRow)
	{
		TArray<TSharedPtr<FJsonValue>> More;
		for (int32 At = MaxPerRow; At < Planners.Num(); ++At)
		{
			More.Add(MakeShared<FJsonValueString>(Planners[At]->AsObject()->GetStringField(TEXT("capability"))));
		}
		Planners.SetNum(MaxPerRow);
		Row.SetArrayField(TEXT("morePlanners"), More);
	}
	if (Planners.Num() > 0) Row.SetArrayField(TEXT("planners"), Planners);
	return Planners.Num() > 0;
}

void NoteInMessage(FJsonObject& Reply)
{
	Reply.SetStringField(TEXT("message"), Reply.GetStringField(TEXT("message")) +
		TEXT(" A row's planners plan and apply many such calls as one job (a room's furniture, a building, a layout): when the request is that whole job, describe and execute the planner instead."));
}
} // namespace McpSearchPlanners
