// McpExecuteSelectPageTests.cpp — under options.select the default page is sized on what the caller reads
// (McpExecuteSelectPage.cpp).

#include "MCP/Execute/Request/McpExecuteSelectPage.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Execute/McpNativeReceiptRedaction.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
TSharedPtr<FJsonObject> SelectPageRows(int32 Count, int32 WideChars)
{
	TArray<TSharedPtr<FJsonValue>> Items;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("label"), FString::Printf(TEXT("Actor%d"), Index));
		Item->SetStringField(TEXT("wide"), FString::ChrN(WideChars, TEXT('w')));
		Items.Add(MakeShared<FJsonValueObject>(Item));
	}
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetArrayField(TEXT("actors"), Items);
	return Result;
}

TSharedPtr<FJsonObject> SelectPageOptions(const TCHAR* Path)
{
	TSharedPtr<FJsonObject> Options = MakeShared<FJsonObject>();
	Options->SetArrayField(TEXT("select"), {MakeShared<FJsonValueString>(Path)});
	return Options;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpExecuteSelectPageTest, "EngineWire.Gateway.Execute.SelectPage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpExecuteSelectPageTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<FJsonObject> Rows = SelectPageRows(200, 300);
	TestEqual(TEXT("without select the page is the default"), McpExecuteSelect::PageCharsFor(nullptr, Rows, 5000), 5000);
	TestEqual(TEXT("selecting every field keeps the default"), McpExecuteSelect::PageCharsFor(SelectPageOptions(TEXT("actors")), Rows, 5000), 5000);
	const int32 Labels = McpExecuteSelect::PageCharsFor(SelectPageOptions(TEXT("actors.label")), Rows, 5000);
	TestTrue(TEXT("selecting the labels widens the page in whole-row characters"), Labels > 5000 * 10);
	TestTrue(TEXT("never past the safety limit"), Labels <= McpReplyCharBudget);
	const int32 Small = McpExecuteSelect::PageCharsFor(SelectPageOptions(TEXT("actors.label")), SelectPageRows(200, 10), 5000);
	TestTrue(TEXT("a page widens by how much select leaves out"), Small > 5000 && Small < Labels);
	// A reply too large whole is not too large when what the caller keeps of it fits the limit.
	TestTrue(TEXT("the rows as a whole are over the limit"), McpSerializedResultExceeds(Rows, 6000));
	const int64 LabelChars = McpExecuteSelect::CharsAsRead(SelectPageOptions(TEXT("actors.label")), Rows);
	TestTrue(TEXT("their labels alone fit it"), LabelChars > 0 && LabelChars <= 6000);
	TestTrue(TEXT("every field of them does not"), McpExecuteSelect::CharsAsRead(SelectPageOptions(TEXT("actors")), Rows) > 6000);
	TestEqual(TEXT("with no options nothing is judged as read"), McpExecuteSelect::CharsAsRead(nullptr, SelectPageRows(1, 1)), static_cast<int64>(-1));
	const TSharedPtr<FJsonObject> CeilingOnly = MakeShared<FJsonObject>();
	CeilingOnly->SetNumberField(TEXT("maxReplyChars"), 6000);
	TestEqual(TEXT("a ceiling alone trims nothing, so the reply is judged whole"), McpExecuteSelect::CharsAsRead(CeilingOnly, SelectPageRows(1, 1)), static_cast<int64>(-1));
	// What the call for the next page repeats: the select and omit, and nothing else of the options.
	const TSharedPtr<FJsonObject> Mixed = SelectPageOptions(TEXT("actors.label"));
	Mixed->SetNumberField(TEXT("maxReplyChars"), 6000);
	const TSharedPtr<FJsonObject> Repeated = McpExecuteSelect::TrimOptions(Mixed);
	TestTrue(TEXT("the next page's call repeats the select alone"), Repeated.IsValid() && Repeated->HasField(TEXT("select")) && Repeated->Values.Num() == 1);
	TestFalse(TEXT("and repeats nothing where nothing trims"), McpExecuteSelect::TrimOptions(CeilingOnly).IsValid());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
