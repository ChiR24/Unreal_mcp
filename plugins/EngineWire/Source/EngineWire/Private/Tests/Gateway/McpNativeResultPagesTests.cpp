// McpNativeResultPagesTests.cpp — a result too large for one reply is paged, not refused (McpNativeResultPages.cpp).

#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Execute/McpNativeReceiptRedaction.h"
#include "MCP/Execute/Results/McpResultTables.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
constexpr int64 PagesTestBudget = 8000;

FMcpPageOwner PagesTestOwner(const TCHAR* Principal)
{
	FMcpPageOwner Owner;
	Owner.Principal = Principal;
	Owner.CapabilityId = TEXT("asset.list");
	Owner.Fingerprint = TEXT("fp-pages");
	Owner.Call = MakeShared<FJsonObject>();
	Owner.Call->SetStringField(TEXT("tool"), TEXT("manage_asset"));
	Owner.Call->SetStringField(TEXT("action"), TEXT("list"));
	return Owner;
}

TSharedPtr<FJsonObject> PagesTestResult(int32 Count, int32 ItemChars)
{
	TArray<TSharedPtr<FJsonValue>> Items;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
		Item->SetNumberField(TEXT("index"), Index);
		Item->SetStringField(TEXT("path"), FString::ChrN(ItemChars, TEXT('a')));
		Items.Add(MakeShared<FJsonValueObject>(Item));
	}
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetBoolField(TEXT("success"), true);
	Result->SetStringField(TEXT("message"), TEXT("listed"));
	Result->SetArrayField(TEXT("assets"), Items);
	return Result;
}

int32 PagesTestNumber(const TSharedPtr<FJsonObject>& Page, const TCHAR* Field)
{
	return static_cast<int32>(Page->GetNumberField(Field));
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpNativeResultPagesReadThroughTest,
	"EngineWire.Gateway.ResultPages.ReadThrough",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpNativeResultPagesReadThroughTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpPageOwner Owner = PagesTestOwner(TEXT("scoped:reader"));
	Owner.ReadAs = MakeShared<FJsonObject>();
	Owner.ReadAs->SetArrayField(TEXT("select"), {MakeShared<FJsonValueString>(TEXT("assets.path"))}); // the long field: it still pages
	FMcpResultPage Page;
	if (!TestTrue(TEXT("an oversized array pages"), McpFirstResultPage(PagesTestResult(60, 300), PagesTestBudget, Owner, Page)))
	{
		return false;
	}
	TestEqual(TEXT("the page names the cut array"), Page.Page->GetStringField(TEXT("field")), FString(TEXT("assets")));
	TestEqual(TEXT("the total is every item"), PagesTestNumber(Page.Page, TEXT("total")), 60);
	TestTrue(TEXT("the rest of the result is kept"), Page.Result->HasField(TEXT("message")));
	// The whole list is kept as a typed table behind the page's handle, for query_result.
	FString Code;
	const TSharedPtr<const McpResultTables::FTable> Table = McpResultTables::Find(Page.Page->GetStringField(TEXT("handle")), Owner.Principal, Code);
	TestTrue(TEXT("the handle finds every item"), Table.IsValid() && Table->Rows.Num() == 60);
	TestEqual(TEXT("the schema names both columns"), Page.Page->GetArrayField(TEXT("schema")).Num(), 2);
	const TSharedPtr<FJsonObject>* QueryCall = nullptr;
	TestTrue(TEXT("the first page names the call that queries the handle"),
		Page.Page->TryGetObjectField(TEXT("queryCall"), QueryCall) && (*QueryCall)->GetStringField(TEXT("action")) == TEXT("query_result") &&
		(*QueryCall)->GetObjectField(TEXT("params"))->GetStringField(TEXT("handle")) == Page.Page->GetStringField(TEXT("handle")));
	const FString Cursor = Page.Page->GetStringField(TEXT("cursor"));
	TestTrue(TEXT("a cursor names the next page"), !Cursor.IsEmpty() && Page.Page->HasField(TEXT("nextCall")));
	TestEqual(TEXT("the next call repeats the call's own routing"),
		Page.Page->GetObjectField(TEXT("nextCall"))->GetStringField(TEXT("action")), FString(TEXT("list")));
	const TSharedPtr<FJsonObject> NextOptions = Page.Page->GetObjectField(TEXT("nextCall"))->GetObjectField(TEXT("options"));
	TestTrue(TEXT("with the cursor and the first call's select, so the next page is trimmed as this one"),
		NextOptions->GetStringField(TEXT("pageCursor")) == Cursor && NextOptions->HasField(TEXT("select")) && NextOptions->Values.Num() == 2);

	FMcpResultPage Wrong;
	TestEqual(TEXT("another principal is refused"),
		McpNextResultPage(Cursor, PagesTestOwner(TEXT("scoped:other")), PagesTestBudget, Wrong), FString(TEXT("PAGE_CURSOR_MISMATCH")));

	const int32 FirstReturned = PagesTestNumber(Page.Page, TEXT("returned"));
	int32 Read = FirstReturned;
	int32 Pages = 1;
	while (Page.Page->HasField(TEXT("cursor")) && Pages < 60)
	{
		const FString Next = Page.Page->GetStringField(TEXT("cursor"));
		if (!TestEqual(TEXT("each page follows on"), McpNextResultPage(Next, Owner, PagesTestBudget, Page), FString()))
		{
			return false;
		}
		TestEqual(TEXT("the page starts where the last ended"), PagesTestNumber(Page.Page, TEXT("offset")), Read);
		Read += PagesTestNumber(Page.Page, TEXT("returned"));
		++Pages;
	}
	TestEqual(TEXT("every item is read exactly once"), Read, 60);
	TestTrue(TEXT("it took more than one page"), Pages > 1);
	// A cursor that moved its result on read the page after it the second time: a replayed first receipt skipped one.
	TestEqual(TEXT("an earlier cursor reads its page again"), McpNextResultPage(Cursor, Owner, PagesTestBudget, Wrong), FString());
	TestEqual(TEXT("from the same offset"), PagesTestNumber(Wrong.Page, TEXT("offset")), FirstReturned);
	FString Id;
	Cursor.Split(TEXT(":"), &Id, nullptr, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	for (const TCHAR* Forged : {TEXT(":0"), TEXT(":60"), TEXT(":-1"), TEXT(":01"), TEXT(":1x"), TEXT("")})
	{
		TestEqual(TEXT("an offset no page issued is refused"),
			McpNextResultPage(Id + Forged, Owner, PagesTestBudget, Wrong), FString(TEXT("PAGE_CURSOR_EXPIRED")));
	}
	// An offset inside the result that no page handed out read a page overlapping the first.
	const FString Inside = Id + TEXT(":") + FString::FromInt(static_cast<int32>(FirstReturned) - 1);
	TestEqual(TEXT("an inside offset no page issued is refused"),
		McpNextResultPage(Inside, Owner, PagesTestBudget, Wrong), FString(TEXT("PAGE_CURSOR_EXPIRED")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpNativeResultPagesRefusalTest,
	"EngineWire.Gateway.ResultPages.Refusal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpNativeResultPagesRefusalTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpPageOwner Owner = PagesTestOwner(TEXT("scoped:reader"));
	FMcpResultPage Page;
	TSharedPtr<FJsonObject> Text = MakeShared<FJsonObject>();
	Text->SetStringField(TEXT("log"), FString::ChrN(20000, TEXT('x')));
	TestFalse(TEXT("a result with no array is not paged"), McpFirstResultPage(Text, PagesTestBudget, Owner, Page));
	TestFalse(TEXT("an item too large for a reply is not paged"),
		McpFirstResultPage(PagesTestResult(3, 9000), PagesTestBudget, Owner, Page));
	TestEqual(TEXT("a cursor never issued is refused"),
		McpNextResultPage(TEXT("never-issued"), Owner, PagesTestBudget, Page), FString(TEXT("PAGE_CURSOR_EXPIRED")));

	// options.maxReplyChars: a small ceiling pages, and the continuation (which sends only the cursor) keeps it.
	FMcpResultPage Small;
	if (TestTrue(TEXT("a 1500-character ceiling still pages"), McpFirstResultPage(PagesTestResult(20, 100), 1500, Owner, Small)))
	{
		const int32 Left = 20 - PagesTestNumber(Small.Page, TEXT("returned"));
		FMcpResultPage Later;
		TestEqual(TEXT("the next page reads on"),
			McpNextResultPage(Small.Page->GetStringField(TEXT("cursor")), Owner, McpReplyCharBudget, Later), FString());
		TestTrue(TEXT("within the first page's ceiling"), PagesTestNumber(Later.Page, TEXT("returned")) < Left);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpNativeResultPagesImageOnceTest,
	"EngineWire.Gateway.ResultPages.ImageOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// An image kept with the rest went out again with every page and, against the flat later-page budget, left room for
// one item per page.
bool FMcpNativeResultPagesImageOnceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpPageOwner Owner = PagesTestOwner(TEXT("scoped:reader"));
	const TSharedPtr<FJsonObject> Result = PagesTestResult(60, 300);
	Result->SetStringField(TEXT("imageBase64"), FString::ChrN(6000, TEXT('i')));
	FMcpResultPage Page;
	if (!TestTrue(TEXT("a result with an image pages"), McpFirstResultPage(Result, PagesTestBudget + 6000, Owner, Page)))
	{
		return false;
	}
	TestTrue(TEXT("the first page carries the image"), Page.Result->HasField(TEXT("imageBase64")));
	const int32 FirstReturned = PagesTestNumber(Page.Page, TEXT("returned"));
	TestEqual(TEXT("the next page follows on"), McpNextResultPage(Page.Page->GetStringField(TEXT("cursor")), Owner, PagesTestBudget, Page), FString());
	TestFalse(TEXT("later pages leave the image out"), Page.Result->HasField(TEXT("imageBase64")));
	TestTrue(TEXT("later pages keep their whole budget"), PagesTestNumber(Page.Page, TEXT("returned")) >= FirstReturned);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpNativeResultPagesSeveralListsTest,
	"EngineWire.Gateway.ResultPages.SeveralLists",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A material's parameters, expressions and connections: no one list carries the size, so with the largest paged the
// other two were still over the ceiling, and the reply was refused.
bool FMcpNativeResultPagesSeveralListsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpPageOwner Owner = PagesTestOwner(TEXT("scoped:reader"));
	const TSharedPtr<FJsonObject> Result = PagesTestResult(20, 150);
	const TCHAR* const Fields[] = {TEXT("assets"), TEXT("parameters"), TEXT("expressions")};
	Result->SetArrayField(Fields[1], PagesTestResult(20, 150)->GetArrayField(Fields[0]));
	Result->SetArrayField(Fields[2], PagesTestResult(20, 150)->GetArrayField(Fields[0]));
	// A [width, height] pair the output schema holds to two items is no list of rows: it goes whole on every page.
	TArray<TSharedPtr<FJsonValue>> Resolution;
	Resolution.Add(MakeShared<FJsonValueNumber>(1920));
	Resolution.Add(MakeShared<FJsonValueNumber>(1080));
	Result->SetArrayField(TEXT("outputResolution"), Resolution);
	const TSharedPtr<FJsonObject> Pair = MakeShared<FJsonObject>();
	Pair->SetStringField(TEXT("type"), TEXT("array"));
	Pair->SetNumberField(TEXT("minItems"), 2);
	Pair->SetNumberField(TEXT("maxItems"), 2);
	const TSharedPtr<FJsonObject> Properties = MakeShared<FJsonObject>();
	Properties->SetObjectField(TEXT("outputResolution"), Pair);
	const TSharedPtr<FJsonObject> Schema = MakeShared<FJsonObject>();
	Schema->SetObjectField(TEXT("properties"), Properties);
	FMcpResultPage Page;
	TestFalse(TEXT("the largest list alone leaves too much"), McpFirstResultPage(Result, 4000, Owner, Page, false, Schema));
	if (!TestTrue(TEXT("every list pages in turn"), McpFirstResultPage(Result, 4000, Owner, Page, true, Schema)))
	{
		return false;
	}
	TestEqual(TEXT("the page names the first list it has rows of"), Page.Page->GetStringField(TEXT("field")), FString(Fields[0]));
	// Each list is kept whole as its own typed table, behind the handle in its row; the page's handle is the first's.
	TSet<FString> Handles;
	for (const TSharedPtr<FJsonValue>& ListRow : Page.Page->GetArrayField(TEXT("lists")))
	{
		FString Code;
		const FString Handle = ListRow->AsObject()->GetStringField(TEXT("handle"));
		const TSharedPtr<const McpResultTables::FTable> Table = McpResultTables::Find(Handle, Owner.Principal, Code);
		TestTrue(TEXT("each list's handle finds its every row"), Table.IsValid() && Table->Rows.Num() == 20);
		TestTrue(TEXT("each list's row names its columns"), ListRow->AsObject()->HasField(TEXT("schema")));
		Handles.Add(Handle);
	}
	TestEqual(TEXT("each list has a handle of its own"), Handles.Num(), 3);
	TestTrue(TEXT("the page's handle is its first list's"), Handles.Contains(Page.Page->GetStringField(TEXT("handle"))));
	TMap<FString, int32> Read;
	for (int32 Pages = 1; Pages <= 40; ++Pages)
	{
		TestFalse(TEXT("each page keeps to the ceiling"), McpSerializedResultExceeds(Page.Result, 4000));
		TestTrue(TEXT("the rest of the result is kept"), Page.Result->HasField(TEXT("message")));
		TestEqual(TEXT("lists has a row for each list, the pair not among them"), Page.Page->GetArrayField(TEXT("lists")).Num(), 3);
		TestEqual(TEXT("the pair is whole on every page"), Page.Result->GetArrayField(TEXT("outputResolution")).Num(), 2);
		for (const TCHAR* Field : Fields)
		{
			const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
			if (!TestTrue(TEXT("every list is on every page"), Page.Result->TryGetArrayField(Field, Rows) && Rows))
			{
				return false;
			}
			for (const TSharedPtr<FJsonValue>& Row : *Rows)
			{
				TestEqual(TEXT("rows come in order, each once"), static_cast<int32>(Row->AsObject()->GetNumberField(TEXT("index"))), Read.FindOrAdd(Field)++);
			}
		}
		if (!Page.Page->HasField(TEXT("cursor")))
		{
			break;
		}
		if (!TestEqual(TEXT("the next page reads on"), McpNextResultPage(Page.Page->GetStringField(TEXT("cursor")), Owner, McpReplyCharBudget, Page), FString()))
		{
			return false;
		}
	}
	for (const TCHAR* Field : Fields)
	{
		TestEqual(TEXT("every row of every list is read"), Read.FindRef(Field), 20);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpNativeResultPagesAsReadTest,
	"EngineWire.Gateway.ResultPages.AsRead",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpNativeResultPagesAsReadTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// 60 rows of some 320 characters. Under the first call's select a page holds what the caller reads of them.
	FMcpPageOwner Trimmed = PagesTestOwner(TEXT("scoped:reader"));
	Trimmed.ReadAs = MakeShared<FJsonObject>();
	Trimmed.ReadAs->SetArrayField(TEXT("select"), {MakeShared<FJsonValueString>(TEXT("assets.index"))});
	FMcpResultPage Whole;
	FMcpResultPage AsRead;
	TestTrue(TEXT("whole rows page"), McpFirstResultPage(PagesTestResult(60, 300), PagesTestBudget, PagesTestOwner(TEXT("scoped:reader")), Whole));
	TestTrue(TEXT("trimmed rows page"), McpFirstResultPage(PagesTestResult(60, 300), PagesTestBudget, Trimmed, AsRead));
	TestTrue(TEXT("a page of whole rows holds some of them"), PagesTestNumber(Whole.Page, TEXT("returned")) < 30);
	TestEqual(TEXT("read by index alone, one page holds them all"), PagesTestNumber(AsRead.Page, TEXT("returned")), 60);
	TestEqual(TEXT("and the page still carries the whole rows for the receipt to trim"),
		AsRead.Result->GetArrayField(TEXT("assets"))[0]->AsObject()->GetStringField(TEXT("path")).Len(), 300);
	// A row too large for a page whole still pages when what is read of it fits.
	FMcpResultPage Big;
	TestFalse(TEXT("a row over the budget does not page whole"), McpFirstResultPage(PagesTestResult(3, 9000), PagesTestBudget, PagesTestOwner(TEXT("scoped:reader")), Big));
	TestTrue(TEXT("it pages when only its index is read"), McpFirstResultPage(PagesTestResult(3, 9000), PagesTestBudget, Trimmed, Big));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
