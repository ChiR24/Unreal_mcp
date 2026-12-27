// McpSearchHeldOutTests.cpp — search as a caller gets it once the encoder is warm (BM25 and the match rules, the dense
// cosine under the hybrid weights, the cross-encoder's fusion, the confident first row), held to floors on requests no
// weight, constant or label was ever fitted on: Data/search-held-out.json, written by another model and prompt than the
// training requests. Measured: top-1, mean reciprocal rank over the first page, and the precision of the first rows
// that carry an execute call (a caller may send those without describing them). The floors are measured counts; raise
// them when a change gains cases, never lower them to make a change pass, and never fit or relabel on this set.
// The same run holds "none of these clearly matches" (Search/Unclear/McpSearchUnclear.cpp) to both sides: how many of the
// requests answered right are told so, and how many jobs nothing is made for are (Data/search-none.json).

#include "Async/ParallelFor.h"
#include "Dom/JsonObject.h"
#include "Interfaces/IPluginManager.h"
#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"
#include "MCP/Gateway/Search/Dense/McpDenseSearch.h"
#include "MCP/Gateway/Search/Unclear/McpSearchUnclear.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

DEFINE_LOG_CATEGORY_STATIC(LogMcpSearchHeldOut, Display, All);

namespace
{
// Measured on the shipped search (5.8.3, warm, 2026-12-10, with the retrained cross-encoder reading unsure requests of
// three words or more): top-1 789 of 960, MRR 0.8770, and 336 confident rows of which 324 right (964 per 1,000). With
// the 64 actions the audio, physics, rendering, character and interior packs add to the catalogue, and the 7 labels
// acceptedLater gives them: top-1 787, MRR 0.8756 (324 confident rows, 311 right). The floors hold that second
// measurement (MRR under the printed rounding), the score the catalogue keeps once those actions are in it. Precision
// is held to the 95% the confident rows promise, as confident rows right per 1,000.
constexpr int32 HeldOutTop1Floor = 787;
constexpr double HeldOutMrrFloor = 0.8755;
constexpr int32 HeldOutConfidentPrecisionPerMille = 950;
// Measured with the rule as chosen on other requests (5.8.3, warm, 2026-12-23): 9 of the 788 answered right are doubted,
// and 37 of the 60 jobs are told so (25 of the 30 outside the editor, 12 of the 30 Unreal ones, which mostly have a near
// relative in the catalogue). Neither may get worse.
constexpr int32 HeldOutFalseAlarmsCeiling = 9;
constexpr int32 NoneFoundFloor = 37;

struct FHeldOutCase
{
	FString Query;
	TArray<FString> Accepted;
};

bool LoadRequests(const TCHAR* File, TArray<FHeldOutCase>& Out, FString& OutError)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("EngineWire"));
	const FString Path = Plugin.IsValid() ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Source"), TEXT("EngineWire"), TEXT("Private"),
		TEXT("Tests"), TEXT("Gateway"), TEXT("Search"), TEXT("Data"), File) : FString();
	FString Text;
	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* Requests = nullptr;
	if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) ||
		!Root.IsValid() || !Root->TryGetArrayField(TEXT("requests"), Requests) || !Requests)
	{
		OutError = FString::Printf(TEXT("no requests at %s"), *Path);
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Each : *Requests)
	{
		const TSharedPtr<FJsonObject> Case = Each->AsObject();
		FHeldOutCase Parsed;
		Parsed.Query = Case->GetStringField(TEXT("query"));
		// A label that has since become an alias (a duplicate folded into the record that does its job) names that record:
		// the label is read as the catalog reads the id, never rewritten.
		const FMcpCanonicalRecordIndex& Index = FMcpCanonicalRecordIndex::Get();
		const TArray<TSharedPtr<FJsonValue>>* Accepted = nullptr;
		if (!Case->TryGetArrayField(TEXT("accepted"), Accepted)) Accepted = nullptr; // a job nothing is made for
		for (const TSharedPtr<FJsonValue>& Id : Accepted ? *Accepted : TArray<TSharedPtr<FJsonValue>>())
		{
			const FString Label = Id->AsString();
			FString Target;
			const bool bAlias = !Index.FindById(Label) && Index.ResolveAlias(Label, Target) == EMcpAliasResolution::Unique;
			Parsed.Accepted.AddUnique(bAlias ? Target : Label);
		}
		Out.Add(MoveTemp(Parsed));
	}
	return Out.Num() > 0;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpSearchHeldOutTest,
	"EngineWire.Gateway.SearchHeldOut",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSearchHeldOutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpCapabilityStore& Store = FMcpCapabilityStore::Get();
	if (!TestTrue(TEXT("capability store is ready"), Store.IsReady())) return false;
	TArray<FHeldOutCase> Cases;
	TArray<FHeldOutCase> None;
	FString Error;
	const bool bLoaded = LoadRequests(TEXT("search-held-out.json"), Cases, Error) && LoadRequests(TEXT("search-none.json"), None, Error);
	if (!TestTrue(*FString::Printf(TEXT("the held-out requests load (%s)"), *Error), bLoaded)) return false;
	McpDenseSearch::Warm(Store);
	// Waited for between frames, as McpDenseSearchTests does: a cold cache takes minutes to encode.
	const double Until = FPlatformTime::Seconds() + 600.0;
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Until, &Store, Cases = MoveTemp(Cases), None = MoveTemp(None)]()
	{
		if (McpDenseSearch::GetState() == McpDenseSearch::EState::Warming && FPlatformTime::Seconds() < Until) return false;
		FString Detail;
		if (!TestTrue(TEXT("search is hybrid (the encoder is ready)"), McpDenseSearch::GetState(&Detail) == McpDenseSearch::EState::Ready))
		{
			AddError(Detail);
			return true;
		}
		int32 Top1 = 0;
		double ReciprocalRanks = 0.0;
		int32 Confident = 0;
		int32 ConfidentRight = 0;
		int32 FalseAlarms = 0;
		FString Ranks; // rank (0: not on the page), request, first row: two runs differ in the lines a change moved
		const auto Search = [&Store](const FString& Query, bool& bOutUnclear)
		{
			FMcpDiscoveryQuery Input;
			Input.Query = Query;
			const TSharedPtr<FJsonObject> Found = McpGatewaySearchCapabilities(Input, Store, [](const FString&) { return true; });
			const TSharedPtr<FJsonObject> Judged = McpSearchUnclear::Judge(Found, Input, Store, false);
			const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
			bOutUnclear = Judged.IsValid() && (Judged->HasField(TEXT("noClearMatch")) || (Judged->TryGetArrayField(TEXT("results"), Rows) && Rows->Num() == 0));
			return Found;
		};
		// Side by side, as requests of several callers are answered: one after another the thousand took eight minutes.
		struct FAnswer
		{
			TSharedPtr<FJsonObject> Reply;
			bool bUnclear = false;
		};
		const auto Ask = [&Search](const TArray<FHeldOutCase>& Asked)
		{
			TArray<FAnswer> Answers;
			Answers.SetNum(Asked.Num());
			ParallelFor(Asked.Num(), [&](int32 At) { Answers[At].Reply = Search(Asked[At].Query, Answers[At].bUnclear); }, EParallelForFlags::Unbalanced);
			return Answers;
		};
		const TArray<FAnswer> Answers = Ask(Cases);
		for (int32 At = 0; At < Cases.Num(); ++At)
		{
			const FHeldOutCase& Case = Cases[At];
			const bool bUnclear = Answers[At].bUnclear;
			const TSharedPtr<FJsonObject> Reply = Answers[At].Reply;
			const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
			if (!Reply.IsValid() || !Reply->TryGetArrayField(TEXT("results"), Rows) || !Rows) continue;
			int32 RightAt = 0;
			for (int32 Rank = 0; Rank < Rows->Num(); ++Rank)
			{
				const TSharedPtr<FJsonObject> Row = (*Rows)[Rank]->AsObject();
				const bool bRight = Case.Accepted.Contains(Row->GetStringField(TEXT("capability")));
				if (Rank == 0 && Row->HasField(TEXT("executeCall")))
				{
					++Confident;
					ConfidentRight += bRight ? 1 : 0;
				}
				if (!bRight) continue;
				Top1 += Rank == 0 ? 1 : 0;
				FalseAlarms += Rank == 0 && bUnclear ? 1 : 0;
				ReciprocalRanks += 1.0 / (Rank + 1);
				RightAt = Rank + 1;
				break;
			}
			Ranks += FString::Printf(TEXT("%d\t%s\t%s\n"), RightAt, *Case.Query, Rows->Num() > 0 ? *(*Rows)[0]->AsObject()->GetStringField(TEXT("capability")) : TEXT("-"));
		}
		FFileHelper::SaveStringToFile(Ranks, *FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("search-held-out-ranks.tsv")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		int32 NoneFound = 0;
		for (const FAnswer& Answer : Ask(None))
		{
			NoneFound += Answer.bUnclear ? 1 : 0;
		}
		UE_LOG(LogMcpSearchHeldOut, Display, TEXT("%s"), *FString::Printf(TEXT("held-out: told that nothing clearly matches: %d of %d answered right, %d of %d nothing is made for"),
			FalseAlarms, Top1, NoneFound, None.Num()));
		TestTrue(*FString::Printf(TEXT("%d right first rows are doubted, at most %d"), FalseAlarms, HeldOutFalseAlarmsCeiling), FalseAlarms <= HeldOutFalseAlarmsCeiling);
		TestTrue(*FString::Printf(TEXT("%d jobs nothing is made for are told so, at least %d"), NoneFound, NoneFoundFloor), NoneFound >= NoneFoundFloor);
		const double Mrr = ReciprocalRanks / Cases.Num();
		const int32 PerMille = Confident > 0 ? ConfidentRight * 1000 / Confident : 0; // no confident row is no precision
		UE_LOG(LogMcpSearchHeldOut, Display, TEXT("%s"), *FString::Printf(TEXT("held-out: top-1 %d / %d, MRR %.4f, confident rows %d of which %d right (%d per 1,000)"),
			Top1, Cases.Num(), Mrr, Confident, ConfidentRight, PerMille));
		TestTrue(*FString::Printf(TEXT("top-1 %d holds the floor %d"), Top1, HeldOutTop1Floor), Top1 >= HeldOutTop1Floor);
		TestTrue(*FString::Printf(TEXT("MRR %.4f holds the floor %.4f"), Mrr, HeldOutMrrFloor), Mrr >= HeldOutMrrFloor);
		TestTrue(*FString::Printf(TEXT("confident rows are right %d per 1,000, at least %d"), PerMille, HeldOutConfidentPrecisionPerMille),
			PerMille >= HeldOutConfidentPrecisionPerMille);
		return true;
	}));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
