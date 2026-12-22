// McpNativeGatewaySearchRerankTests.cpp — known answers for field-weighted BM25 (Search/McpSearchBm25.h) and the
// reranker that orders search results (Search/McpSearchRerank.h): a word in a record's names outweighs it in prose, a
// record neither the match rules nor BM25 score is no result, the first row scores the scale, and a request in a user's
// own words finds the capability it means. The catalog's index takes the frozen statistics, so records added to it
// leave the others' scores where they were.

#include "MCP/Gateway/Search/McpSearchBm25.h"
#include "MCP/Gateway/Search/McpSearchRerank.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"
#include "MCP/Gateway/McpNativeGatewaySearchMatch.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
FMcpCapabilityRecord RerankTestRecord(const TCHAR* Id, const TCHAR* Summary, const TCHAR* Effect)
{
	FMcpCapabilityRecord Record;
	Record.Id = Id;
	Record.Summary = Summary;
	Record.Effect = Effect;
	Record.Family = TEXT("test-family");
	Record.Domain = TEXT("test");
	Record.Parent = TEXT("manage_test");
	return Record;
}

FString RerankTestFirst(const TCHAR* Query)
{
	FMcpDiscoveryQuery Input;
	Input.Query = Query;
	Input.Limit = 1;
	const TSharedPtr<FJsonObject> Reply = McpGatewaySearchCapabilities(Input, FMcpCapabilityStore::Get(), [](const FString&) { return true; });
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	FString Id;
	if (Reply.IsValid() && Reply->TryGetArrayField(TEXT("results"), Rows) && Rows->Num() > 0)
	{
		(*Rows)[0]->AsObject()->TryGetStringField(TEXT("capability"), Id);
	}
	return Id;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpSearchBm25Test,
	"EngineWire.Gateway.SearchRerank.Bm25",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSearchBm25Test::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TArray<FString> Terms;
	McpSearchBm25Terms(TEXT("Play a SoundCue on the actors"), Terms);
	TestEqual(TEXT("CamelCase is split, function words dropped, plurals folded"), FString::Join(Terms, TEXT(" ")), FString(TEXT("play sound cue actor")));

	const TArray<FMcpCapabilityRecord> Records = {
		RerankTestRecord(TEXT("manage_test.set_collision"), TEXT("Change what an actor blocks."), TEXT("write")),
		RerankTestRecord(TEXT("manage_test.set_visibility"), TEXT("Hide an actor, keeping its collision."), TEXT("write")),
		RerankTestRecord(TEXT("manage_test.list_things"), TEXT("List the things in a level."), TEXT("read")),
	};
	const FMcpSearchBm25Index Index(Records);
	TestEqual(TEXT("a word no record holds has no idf"), Index.Idf(TEXT("dragon")), 0.0);
	TestTrue(TEXT("a word fewer records hold has more idf"), Index.Idf(TEXT("thing")) > Index.Idf(TEXT("collision")) && Index.Idf(TEXT("collision")) > Index.Idf(TEXT("test")));
	const TArray<FString> Collision = { TEXT("collision") };
	const double InName = Index.Score(Index.GetRecords()[0], Collision, McpBm25FieldWeights);
	const double InProse = Index.Score(Index.GetRecords()[1], Collision, McpBm25FieldWeights);
	TestTrue(TEXT("a word in the record's names outweighs it in its summary"), InName > InProse && InProse > 0.0);
	TestEqual(TEXT("a record without the word scores nothing"), Index.Score(Index.GetRecords()[2], Collision, McpBm25FieldWeights), 0.0);

	// Candidates as search builds them: every record, with the match rules' score where one fired.
	const TArray<FString> Words = { TEXT("set"), TEXT("collision") };
	const TSet<FString> NoGeneric;
	TArray<FMcpRerankCandidate> Candidates;
	for (int32 At = 0; At < Records.Num(); ++At)
	{
		FMcpRerankCandidate& Candidate = Candidates.AddDefaulted_GetRef();
		Candidate.Record = At;
		FMcpSearchMatch Match;
		if (McpSearchScoreRecord(Records[At], TEXT("set collision"), Words, Words, false, NoGeneric, Match)) Candidate.RuleScore = Match.Score;
	}
	McpSearchRerank(Index, Records, TEXT("set collision"), Words, Candidates);
	if (!TestEqual(TEXT("a record neither the match rules nor BM25 score is dropped"), Candidates.Num(), 2))
	{
		return false;
	}
	const FMcpRerankCandidate* First = Candidates[0].Score >= Candidates[1].Score ? &Candidates[0] : &Candidates[1];
	TestEqual(TEXT("the record the request names comes first"), Records[First->Record].Id, FString(TEXT("manage_test.set_collision")));
	TestEqual(TEXT("the first row scores the scale"), First->Score, 1000000);
	TestEqual(TEXT("the request holds every word of its action"), First->Features[static_cast<int32>(EMcpRerankFeature::OwnCovered)], 1.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpSearchRerankWordingTest,
	"EngineWire.Gateway.SearchRerank.Wording",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSearchRerankWordingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!TestTrue(TEXT("capability store is ready"), FMcpCapabilityStore::Get().IsReady()))
	{
		return false;
	}
	// Requests worded in a user's own words, which the catalog's names do not hold (tests/eval/wording-probe.data.ts).
	TestEqual(TEXT("an icy floor is a physical material"), RerankTestFirst(TEXT("make the floor icy so things slide on it")),
		FString(TEXT("animation_physics.create_physical_material")));
	// Two capabilities read an enum's values: get_enum a Blueprint enum, inspect_class (kind struct) any enum.
	const FString EnumReader = RerankTestFirst(TEXT("what values does the weapon type enum have"));
	TestTrue(*FString::Printf(TEXT("a read question reads (%s)"), *EnumReader),
		EnumReader == TEXT("enum.get_enum") || EnumReader == TEXT("inspect.inspect_class"));
	TestEqual(TEXT("flickering is z-fighting"), RerankTestFirst(TEXT("stop the flickering z fighting")), FString(TEXT("control_actor.fix_coplanar")));
	TestEqual(TEXT("a delete deletes"), RerankTestFirst(TEXT("delete the row named Sword from the item table")), FString(TEXT("datatable.delete_data_table_row")));
	// And the catalog's own words still name the capability.
	TestEqual(TEXT("save level"), RerankTestFirst(TEXT("save level")), FString(TEXT("manage_level.save")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpSearchRerankFrozenStatisticsTest,
	"EngineWire.Gateway.SearchRerank.FrozenStatistics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSearchRerankFrozenStatisticsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpCapabilityStore& Store = FMcpCapabilityStore::Get();
	const FMcpSearchBm25Statistics* Frozen = FMcpSearchBm25Statistics::Frozen();
	if (!TestTrue(TEXT("capability store is ready"), Store.IsReady()) || !TestNotNull(TEXT("Resources/Search/bm25-statistics.json reads"), Frozen))
	{
		return false;
	}
	// Five records a plugin might add, in words many catalog records hold.
	const TArray<FMcpCapabilityRecord>& Catalog = Store.GetRecords();
	TArray<FMcpCapabilityRecord> Grown = Catalog;
	for (int32 At = 0; At < 5; ++At)
	{
		Grown.Add(RerankTestRecord(*FString::Printf(TEXT("manage_test.spawn_sound_%d"), At), TEXT("Spawn an actor that plays a sound in the level."), TEXT("write")));
	}
	const TArray<FString> Words = { TEXT("spawn"), TEXT("actor"), TEXT("sound"), TEXT("level") };
	const auto Moved = [&Catalog, &Grown, &Words](const FMcpSearchBm25Statistics* Statistics)
	{
		const FMcpSearchBm25Index Before(Catalog, Statistics);
		const FMcpSearchBm25Index After(Grown, Statistics);
		int32 Count = 0;
		for (int32 At = 0; At < Catalog.Num(); ++At)
		{
			const double Was = Before.Score(Before.GetRecords()[At], Words, McpBm25FieldWeights);
			Count += Was != After.Score(After.GetRecords()[At], Words, McpBm25FieldWeights) ? 1 : 0;
		}
		return Count;
	};
	TestEqual(TEXT("with the frozen statistics, the added records move no catalog record's score"), Moved(Frozen), 0);
	TestTrue(TEXT("counting the records' own statistics, they move many"), Moved(nullptr) > 100);
	TestEqual(TEXT("the catalog's index takes the frozen statistics"), FMcpSearchBm25Index::Get(Store).Idf(TEXT("actor")),
		FMcpSearchBm25Index(Catalog, Frozen).Idf(TEXT("actor")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
