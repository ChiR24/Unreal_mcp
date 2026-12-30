// Copyright (c) 2025 EngineWire Contributors
// A describe whose caller gave maxBytes (Gateway/Describe/McpNativeGatewayDescribeFit.cpp), over every capability of the catalog.

#include "MCP/Gateway/Describe/McpNativeGatewayDescribeFamily.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayCatalog.h"
#include "MCP/Gateway/McpNativeGatewayDescribe.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"
#include "MCP/Gateway/Search/McpSearchSupport.h"
#include "MCP/Protocol/McpJsonRpcReplyCompaction.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDescribeFitTest, "EngineWire.Gateway.DescribeFit", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace DescribeFitTests
{
TSharedPtr<FJsonObject> Describe(const FMcpCapabilityRecord& Record, const TCHAR* Param, int32 Limit)
{
	FMcpDiscoveryQuery Input;
	Input.Tool = Record.Parent;
	Input.Action = McpCapabilityPublicAction(Record);
	Input.bHasAction = true;
	Input.Param = Param;
	Input.bHasParam = !Input.Param.IsEmpty();
	Input.MaxBytes = Limit;
	const TSharedPtr<FJsonObject> Out = McpGatewayDescribeCapability(Input, FMcpCapabilityStore::Get(), [](const FString&) { return true; });
	if (Limit > 0) McpFitContract(Out, Limit);
	return Out;
}

int32 Length(const TSharedPtr<FJsonObject>& Reply)
{
	int32 Chars = 0;
	McpSearchSupport::RenderedLength(McpJsonRpcReply::MakeCompactReply(Reply), Chars);
	return Chars;
}

// Each parameter's name, with its type and whether it is required.
FString Takes(const TSharedPtr<FJsonObject>& Contract)
{
	FString Out;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (Contract->TryGetArrayField(TEXT("parameters"), Rows))
	{
		for (const TSharedPtr<FJsonValue>& Row : *Rows)
		{
			FString Type;
			Row->AsObject()->TryGetStringField(TEXT("type"), Type);
			Out += Row->AsObject()->GetStringField(TEXT("name")) + TEXT(" ") + Type + (Row->AsObject()->GetBoolField(TEXT("required")) ? TEXT(" required;") : TEXT(";"));
		}
	}
	return Out;
}
} // namespace DescribeFitTests

// With a limit of 4,000 characters most contracts past it fit, together they take little more than half, each says when something was
// left out, and what a call is made of stays: every parameter, the consent grant, the next call. The record itself loses nothing.
bool FMcpDescribeFitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace DescribeFitTests;
	const FMcpCapabilityStore& Store = FMcpCapabilityStore::Get();
	if (!TestTrue(TEXT("the catalog is loaded"), Store.IsReady())) return false;
	int32 Long = 0, Fit = 0, Before = 0, After = 0;
	for (const FMcpCapabilityRecord& Record : Store.GetRecords())
	{
		if (Record.DispatchByActions.Num() > 1) continue; // a family has its index
		const TSharedPtr<FJsonObject> Whole = Describe(Record, TEXT(""), 0);
		const TSharedPtr<FJsonObject> Short = Describe(Record, TEXT(""), 4000);
		const int32 Was = Length(Whole), Is = Length(Short);
		TestEqual(FString::Printf(TEXT("%s says when something was left out"), *Record.Id), Short->HasField(TEXT("leftOut")), Is != Was);
		TestEqual(FString::Printf(TEXT("%s keeps what a call is made of"), *Record.Id), Takes(Short), Takes(Whole));
		for (const TCHAR* Field : {TEXT("consentGrant"), TEXT("nextCall"), TEXT("inputSchema"), TEXT("summary")})
		{
			TestEqual(FString::Printf(TEXT("%s keeps %s"), *Record.Id, Field), Short->HasField(Field), Whole->HasField(Field));
		}
		if (Was <= 4000)
		{
			TestEqual(FString::Printf(TEXT("%s fits, so it is whole"), *Record.Id), Is, Was);
			continue;
		}
		++Long;
		Fit += Is <= 4000;
		Before += Was;
		After += Is;
		TestTrue(FString::Printf(TEXT("%s is a tenth shorter, or whole"), *Record.Id), Is <= Was * 9 / 10 || Is == Was);
		TestEqual(FString::Printf(TEXT("%s: the record lost nothing"), *Record.Id), Length(Describe(Record, TEXT(""), 0)), Was);
	}
	AddInfo(FString::Printf(TEXT("%d contracts past 4000 characters: %d of them fit now, %d characters before, %d after"), Long, Fit, Before, After));
	TestTrue(FString::Printf(TEXT("most of them fit (%d of %d)"), Fit, Long), Long > 50 && Fit * 2 > Long);
	TestTrue(FString::Printf(TEXT("together they are much shorter (%d, %d)"), Before, After), After * 10 < Before * 6);

	const FMcpCapabilityRecord* const Script = Store.FindByParentAction(TEXT("system_control"), TEXT("run_script"));
	if (!TestNotNull(TEXT("run_script is there"), Script)) return false;
	const TSharedPtr<FJsonObject> One = Describe(*Script, TEXT("script"), 1200);
	FString Text;
	One->GetObjectField(TEXT("schema"))->TryGetStringField(TEXT("description"), Text);
	TestTrue(FString::Printf(TEXT("one parameter in brief: %d characters, its text to the end of a sentence"), Length(One)), Length(One) <= 1200 && Text.Len() > 100 && Text.EndsWith(TEXT(".")));
	TestTrue(TEXT("two in brief"), Length(Describe(*Script, TEXT("script,deadlineMs"), 1500)) <= 1500);
	const FString Three = TEXT("One thing. Another, e.g. a third. The end.");
	TestEqual(TEXT("a text ends with a sentence, not with an abbreviation, and one that fits is whole"),
		McpOneLineSummary(Three) + TEXT("|") + McpOneLineSummary(Three, 25) + TEXT("|") + McpOneLineSummary(Three, 35) + TEXT("|") + McpOneLineSummary(Three, 42),
		FString(TEXT("One thing.|One thing.|One thing. Another, e.g. a third.|One thing. Another, e.g. a third. The end.")));
	return true;
}
#endif
