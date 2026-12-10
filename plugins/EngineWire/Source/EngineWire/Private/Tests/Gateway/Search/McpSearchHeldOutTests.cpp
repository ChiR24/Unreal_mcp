// McpSearchHeldOutTests.cpp — search as a caller gets it once the encoder is warm (BM25 and the match rules, the dense
// cosine under the hybrid weights, the cross-encoder's fusion, the confident first row), held to floors on requests no
// weight, constant or label was ever fitted on: Data/search-held-out.json, written by another model and prompt than the
// training requests. Measured: top-1, mean reciprocal rank over the first page, and the precision of the first rows
// that carry an execute call (a caller may send those without describing them). The floors are measured counts; raise
// them when a change gains cases, never lower them to make a change pass, and never fit or relabel on this set.

#include "Dom/JsonObject.h"
#include "Interfaces/IPluginManager.h"
#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"
#include "MCP/Gateway/Search/Dense/McpDenseSearch.h"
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

struct FHeldOutCase
{
	FString Query;
	TArray<FString> Accepted;
};

bool LoadHeldOut(TArray<FHeldOutCase>& Out, FString& OutError)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("EngineWire"));
	const FString Path = Plugin.IsValid() ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Source"), TEXT("EngineWire"), TEXT("Private"),
		TEXT("Tests"), TEXT("Gateway"), TEXT("Search"), TEXT("Data"), TEXT("search-held-out.json")) : FString();
	FString Text;
	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* Requests = nullptr;
	if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) ||
		!Root.IsValid() || !Root->TryGetArrayField(TEXT("requests"), Requests) || !Requests)
	{
		OutError = FString::Printf(TEXT("no held-out requests at %s"), *Path);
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
		for (const TSharedPtr<FJsonValue>& Id : Case->GetArrayField(TEXT("accepted")))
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
	FString Error;
	if (!TestTrue(*FString::Printf(TEXT("the held-out requests load (%s)"), *Error), LoadHeldOut(Cases, Error))) return false;
	McpDenseSearch::Warm(Store);
	// Waited for between frames, as McpDenseSearchTests does: a cold cache takes minutes to encode.
	const double Until = FPlatformTime::Seconds() + 600.0;
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Until, &Store, Cases = MoveTemp(Cases)]()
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
		for (const FHeldOutCase& Case : Cases)
		{
			FMcpDiscoveryQuery Input;
			Input.Query = Case.Query;
			const TSharedPtr<FJsonObject> Reply = McpGatewaySearchCapabilities(Input, Store, [](const FString&) { return true; });
			const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
			if (!Reply.IsValid() || !Reply->TryGetArrayField(TEXT("results"), Rows) || !Rows) continue;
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
				ReciprocalRanks += 1.0 / (Rank + 1);
				break;
			}
		}
		const double Mrr = ReciprocalRanks / Cases.Num();
		const int32 PerMille = Confident > 0 ? ConfidentRight * 1000 / Confident : 1000;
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
