// McpCompactExecuteTests.cpp — an execute reply names each thing once: the asset a write changed stood in handles, changes,
// data and twice in details, and the action under four names when the call used an old one.

#include "MCP/Protocol/McpJsonRpcReplyCompaction.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpCompactExecuteTest,
	"EngineWire.Protocol.CompactExecute",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
FString CompactExecuteTestText(const TCHAR* Json)
{
	TSharedPtr<FJsonObject> Reply;
	FString Text;
	if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Reply) && Reply)
	{
		const TSharedPtr<FJsonObject> Shown = McpJsonRpcReply::MakeCompactReply(Reply);
		FJsonSerializer::Serialize(Shown.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
	}
	return Text;
}

int32 CompactExecuteTestCount(const FString& Text, const FString& Part)
{
	return (Text.Len() - Text.Replace(*Part, TEXT(""), ESearchCase::CaseSensitive).Len()) / Part.Len();
}
}

bool FMcpCompactExecuteTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Write = CompactExecuteTestText(TEXT(R"({"operation":"execute","success":true,"message":"Target is now an Actor.",
		"tool":"manage_blueprint","action":"edit_variable","capabilityId":"blueprint.edit_variable","migratedFrom":{"tool":"manage_blueprint","action":"set_variable_type"},
		"receipt":{"handles":[{"kind":"asset","path":"/Game/A/BP_User"}],"changes":["/Game/A/BP_User"]},
		"data":{"variableName":"Target","details":{"blueprintPath":"/Game/A/BP_User","assetPath":"/Game/A/BP_User","assetName":"BP_User","assetClass":"Blueprint"}}})"));
	TestEqual(TEXT("the changed asset is named once"), CompactExecuteTestCount(Write, TEXT("BP_User")), 1);
	TestTrue(TEXT("in changes"), Write.Contains(TEXT("\"changes\":[\"/Game/A/BP_User\"]")));
	TestTrue(TEXT("what details alone says stays"), Write.Contains(TEXT("\"assetClass\":\"Blueprint\"")));
	TestTrue(TEXT("what ran is its ID, not the names beside it"), Write.Contains(TEXT("\"capabilityId\":\"blueprint.edit_variable\"")) &&
		!Write.Contains(TEXT("migratedFrom")) && !Write.Contains(TEXT("\"tool\"")) && !Write.Contains(TEXT("\"action\"")));

	const FString Read = CompactExecuteTestText(TEXT(R"({"operation":"execute","success":true,"tool":"inspect","action":"find","capabilityId":"inspect.find",
		"receipt":{"handles":[{"kind":"actor","ref":"Lamp_1"},{"kind":"actor","ref":"Lamp_2"}]},"data":{"actorName":"Lamp_1","count":2}})"));
	TestTrue(TEXT("a handle found nowhere else stays"), Read.Contains(TEXT("\"ref\":\"Lamp_2\"")));
	TestFalse(TEXT("one the data names goes"), Read.Contains(TEXT("\"ref\":\"Lamp_1\"")));
	TestFalse(TEXT("a call that named what ran hears no name back"), Read.Contains(TEXT("capabilityId")));
	const FString Bare = CompactExecuteTestText(TEXT(R"({"operation":"execute","success":true,"receipt":{"handles":[{"kind":"asset","path":"/Game/A/M_Rock"}]},"data":{"assetPath":"/Game/A/M_Rock"}})"));
	TestFalse(TEXT("a receipt left with nothing goes"), Bare.Contains(TEXT("receipt")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
