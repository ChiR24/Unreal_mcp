// McpCrossEncoderTests.cpp — search's cross-encoder (Search/Dense/McpCrossEncoder.h): a pair is framed, cut and
// segmented as Hugging Face's tokenizer frames it for the model, the C++ forward pass and head give the score the Python
// reference of the same int8 model gives, and a request of three words or more is ranked with it.

#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/Search/Dense/McpCrossEncoder.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
FString Repeat(const TCHAR* Part, int32 Times, const TCHAR* Lead)
{
	FString Out = Lead;
	for (int32 At = 0; At < Times; ++At) Out += Part;
	return Out.TrimEnd();
}

struct FPairCase
{
	FString Request;
	FString Doc;
	TArray<int32> Ids;      // Hugging Face's pair ids (max_length 256, longest first)
	int32 SecondSegment;    // where segment 1 starts
	float Score;            // the int8 model's logit, from the Python reference forward pass
};

TArray<FPairCase> PairCases()
{
	return {
	{TEXT("make the lights brighter in the level"), TEXT("set light intensity. light; lighting. Changes how bright a light is."), {101, 2191, 1996, 4597, 16176, 1999, 1996, 2504, 102, 2275, 2422, 8015, 1012, 2422, 1025, 7497, 1012, 3431, 2129, 4408, 1037, 2422, 2003, 1012, 102}, 9, 2.73144f},
	{TEXT("make the lights brighter in the level"), TEXT("delete actor. remove actor. Deletes actors from the level."), {101, 2191, 1996, 4597, 16176, 1999, 1996, 2504, 102, 3972, 12870, 3364, 1012, 6366, 3364, 1012, 3972, 12870, 2015, 5889, 2013, 1996, 2504, 1012, 102}, 9, -7.12341f},
	{TEXT("H\u00e9llo, WORLD! It's a test-case"), TEXT("configure_anim_graph_node"), {101, 7592, 1010, 2088, 999, 2009, 1005, 1055, 1037, 3231, 1011, 2553, 102, 9530, 8873, 27390, 2063, 1035, 2019, 5714, 1035, 10629, 1035, 13045, 102}, 13, -7.09649f},
	{TEXT("build a two storey house with stairs between floors and a door on each side of the ground floor"), Repeat(TEXT("building; storeys; stairs; walls; doors; rooms. "), 40, TEXT("compile floor plan. ")), {101, 3857, 1037, 2048, 11676, 2160, 2007, 5108, 2090, 8158, 1998, 1037, 2341, 2006, 2169, 2217, 1997, 1996, 2598, 2723, 102, 4012, 22090, 2723, 2933, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 1025, 4303, 1025, 4734, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 1025, 4303, 1025, 4734, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 1025, 4303, 1025, 4734, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 1025, 4303, 1025, 4734, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 1025, 4303, 1025, 4734, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 1025, 4303, 1025, 4734, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 1025, 4303, 1025, 4734, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 1025, 4303, 1025, 4734, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 1025, 4303, 1025, 4734, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 1025, 4303, 1025, 4734, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 1025, 4303, 1025, 4734, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 1025, 4303, 1025, 4734, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 1025, 4303, 1025, 4734, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 1025, 4303, 1025, 4734, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 1025, 4303, 1025, 4734, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 1025, 4303, 1025, 4734, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 1025, 4303, 1025, 4734, 1012, 2311, 1025, 11676, 2015, 1025, 5108, 1025, 3681, 102}, 21, -1.90217f},
	};
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpCrossEncoderTest,
	"EngineWire.Gateway.CrossEncoder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpCrossEncoderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!TestTrue(*FString::Printf(TEXT("the cross-encoder loads (%s)"), *McpCrossEncoder::OffReason()), McpCrossEncoder::OffReason().IsEmpty())) return false;
	auto Join = [](const TArray<int32>& L) { FString O; for (const int32 V : L) O += FString::Printf(TEXT("%d "), V); return O; };
	TArray<FString> Docs;
	for (const FPairCase& Case : PairCases())
	{
		TArray<int32> Ids;
		TArray<int32> Segments;
		McpCrossEncoder::PairIds(Case.Request, Case.Doc, Ids, Segments);
		TestTrue(*FString::Printf(TEXT("pair ids of '%s': %s, expected %s"), *Case.Request, *Join(Ids), *Join(Case.Ids)), Ids == Case.Ids);
		TestEqual(TEXT("the second segment starts after the first [SEP]"), Segments.Find(1), Case.SecondSegment);
		TArray<float> Scores;
		McpCrossEncoder::Score(Case.Request, {Case.Doc}, Scores);
		TestTrue(*FString::Printf(TEXT("the score of '%s' matches the reference: %.5f, expected %.5f"), *Case.Request, Scores.Num() ? Scores[0] : 0.f, Case.Score),
			Scores.Num() == 1 && FMath::Abs(Scores[0] - Case.Score) < 0.01f);
	}
	// Scored side by side, as search scores them, each pair keeps its own score.
	const TArray<FPairCase> Cases = PairCases();
	TArray<float> Together;
	McpCrossEncoder::Score(Cases[0].Request, {Cases[0].Doc, Cases[1].Doc}, Together);
	TestTrue(TEXT("the record that answers the request scores above the one that does not"), Together.Num() == 2 && Together[0] > Together[1]);
	TestTrue(TEXT("side by side matches one at a time"), Together.Num() == 2 && FMath::Abs(Together[0] - Cases[0].Score) < 0.01f && FMath::Abs(Together[1] - Cases[1].Score) < 0.01f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
