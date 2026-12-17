// McpExecuteSelectPageTests.cpp — under options.select a reply's limits and its pages are sized on what the caller
// reads (McpExecuteSelectPage.cpp).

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
	// A row takes the room the caller reads of it: {"label":"Actor0","wide":"www..."} whole, {"label":"Actor0"} by label.
	const TSharedPtr<FJsonValue> Row = Rows->GetArrayField(TEXT("actors"))[0];
	const int64 WholeRow = McpExecuteSelect::ItemCharsRead(nullptr, TEXT("actors"), Row);
	TestEqual(TEXT("without select a row is sized whole"), WholeRow, static_cast<int64>(328)); // 28 around its 300 w's
	TestEqual(TEXT("under select, by the fields kept of it"), McpExecuteSelect::ItemCharsRead(SelectPageOptions(TEXT("actors.label")), TEXT("actors"), Row), static_cast<int64>(18));
	TestEqual(TEXT("selecting every field is the whole row"), McpExecuteSelect::ItemCharsRead(SelectPageOptions(TEXT("actors")), TEXT("actors"), Row), WholeRow);
	TestEqual(TEXT("a row the select reads nothing of takes no room"), McpExecuteSelect::ItemCharsRead(SelectPageOptions(TEXT("count")), TEXT("actors"), Row), static_cast<int64>(0));
	// A list the output schema does not declare is shown under details, and a path names it there.
	const int64 Folded = McpExecuteSelect::ItemCharsRead(SelectPageOptions(TEXT("details.actors.label")), TEXT("actors"), Row);
	TestTrue(TEXT("a path under details sizes the row it would read there"), Folded >= 18 && Folded < 40);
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
