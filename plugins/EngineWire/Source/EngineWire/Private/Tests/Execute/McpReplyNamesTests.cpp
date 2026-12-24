// Behavioral coverage for the reply names: McpProjectCanonicalOutput fills a declared property from the
// older names its "x-aliases" lists, at the top, inside declared lists and objects, and inside details, and the canonical
// validator accepts the two annotation keywords.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "MCP/Execute/McpNativeGatewaySchemaValidation.h"
#include "MCP/Execute/McpNativeGatewayValidation.h"

namespace
{
TSharedPtr<FJsonObject> ParseReplyNamesJson(const FString& Text)
{
	TSharedPtr<FJsonObject> Object;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	FJsonSerializer::Deserialize(Reader, Object);
	return Object;
}

// actors[] items name actorName from label; nodeId from nodeGuid; details declares members[] whose items name memberName.
TSharedPtr<FJsonObject> ReplyNamesSchema()
{
	return ParseReplyNamesJson(TEXT(
		R"({"type":"object","properties":{)"
		R"("success":{"type":"boolean"},)"
		R"("nodeId":{"type":"string","x-aliases":["nodeGuid"]},)"
		R"("nodeGuid":{"type":"string","deprecated":true},)"
		R"("actors":{"type":"array","items":{"type":"object","additionalProperties":true,"x-unreal-reflection-boundary":true,)"
		R"("properties":{"label":{"type":"string","deprecated":true},"actorName":{"type":"string","x-aliases":["label"]}}}},)"
		R"("details":{"type":"object","x-unreal-reflection-boundary":true,"properties":{"members":{"type":"array","items":{)"
		R"("type":"object","additionalProperties":true,"x-unreal-reflection-boundary":true,)"
		R"("properties":{"memberName":{"type":"string","x-aliases":["name"]}}}}}}}})"));
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpReplyNamesProjectionTest,
	"EngineWire.Gateway.ReplyNames.CanonicalFilledFromAliases",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpReplyNamesProjectionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedPtr<FJsonObject> Schema = ReplyNamesSchema();
	const TSharedPtr<FJsonObject> Result = ParseReplyNamesJson(TEXT(
		R"({"success":true,"data":{"nodeGuid":"A1","actors":[{"label":"Cube","name":"StaticMeshActor_0"},{"label":"Lamp","actorName":"Kept"}],)"
		R"("members":[{"name":"Health","guid":"G1"}]}})"));
	const TSharedPtr<FJsonObject> Out = McpProjectCanonicalOutput(Result, Schema);

	TestEqual(TEXT("nodeId comes from nodeGuid"), Out->GetStringField(TEXT("nodeId")), FString(TEXT("A1")));
	TestEqual(TEXT("the old name keeps answering"), Out->GetStringField(TEXT("nodeGuid")), FString(TEXT("A1")));

	const TArray<TSharedPtr<FJsonValue>>& Actors = Out->GetArrayField(TEXT("actors"));
	if (TestEqual(TEXT("both actors"), Actors.Num(), 2))
	{
		TestEqual(TEXT("an item gains actorName from label"), Actors[0]->AsObject()->GetStringField(TEXT("actorName")), FString(TEXT("Cube")));
		TestEqual(TEXT("label stays"), Actors[0]->AsObject()->GetStringField(TEXT("label")), FString(TEXT("Cube")));
		TestEqual(TEXT("a canonical name the handler gave is not overwritten"), Actors[1]->AsObject()->GetStringField(TEXT("actorName")), FString(TEXT("Kept")));
	}
	const TArray<TSharedPtr<FJsonValue>>& HandlerActors = Result->GetObjectField(TEXT("data"))->GetArrayField(TEXT("actors"));
	TestFalse(TEXT("the handler's own item is not edited"), HandlerActors[0]->AsObject()->HasField(TEXT("actorName")));

	const TSharedPtr<FJsonObject> Details = Out->GetObjectField(TEXT("details"));
	const TArray<TSharedPtr<FJsonValue>>& Members = Details->GetArrayField(TEXT("members"));
	if (TestEqual(TEXT("the undeclared list is folded into details"), Members.Num(), 1))
	{
		TestEqual(TEXT("its items gain memberName"), Members[0]->AsObject()->GetStringField(TEXT("memberName")), FString(TEXT("Health")));
	}

	FMcpSchemaViolationDetail Violation;
	TestTrue(TEXT("the projected reply passes a schema using deprecated and x-aliases"),
		McpValidateObjectAgainstCanonicalSchema(Out, Schema, Violation));
	TestEqual(TEXT("no violation"), Violation.Message, FString());

	// What the handler answered under details is copied, not added to.
	const TSharedPtr<FJsonObject> Held = ParseReplyNamesJson(TEXT(R"({"success":true,"details":{"a":1},"extra":2})"));
	TestTrue(TEXT("a field beside details is folded into the reply's"), McpProjectCanonicalOutput(Held, Schema)->GetObjectField(TEXT("details"))->HasField(TEXT("extra")));
	TestFalse(TEXT("and not into the handler's"), Held->GetObjectField(TEXT("details"))->HasField(TEXT("extra")));

	// A length is counted in characters: two outside the basic plane are four units of text.
	const TSharedPtr<FJsonObject> Short = ParseReplyNamesJson(TEXT(R"({"type":"object","properties":{"t":{"type":"string","maxLength":2}}})"));
	TestTrue(TEXT("two such characters are two"), McpValidateObjectAgainstCanonicalSchema(ParseReplyNamesJson(TEXT("{\"t\":\"\\ud83d\\ude00\\ud83d\\ude00\"}")), Short, Violation));
	TestFalse(TEXT("three letters are three"), McpValidateObjectAgainstCanonicalSchema(ParseReplyNamesJson(TEXT("{\"t\":\"abc\"}")), Short, Violation));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpReplyNamesAbsentAliasTest,
	"EngineWire.Gateway.ReplyNames.NoAliasNoField",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpReplyNamesAbsentAliasTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedPtr<FJsonObject> Out = McpProjectCanonicalOutput(
		ParseReplyNamesJson(TEXT(R"({"success":true,"data":{"nodeGuid":null,"actors":[]}})")), ReplyNamesSchema());
	TestFalse(TEXT("a null alias fills nothing"), Out->HasField(TEXT("nodeId")));
	TestEqual(TEXT("an empty list stays empty"), Out->GetArrayField(TEXT("actors")).Num(), 0);
	return true;
}

#endif
