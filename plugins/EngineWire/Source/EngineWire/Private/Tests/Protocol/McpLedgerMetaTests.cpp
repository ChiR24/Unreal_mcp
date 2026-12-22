// McpLedgerMetaTests.cpp — a tool result hands the receipt ledger's block to the client in _meta and shows the model
// none of it (FMcpJsonRpc::BuildToolResult).

#include "MCP/Protocol/McpJsonRpc.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpLedgerMetaTest,
	"EngineWire.Protocol.LedgerMeta",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpLedgerMetaTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Root = FString::ChrN(64, TEXT('a'));
	TSharedPtr<FJsonObject> Ledger = MakeShared<FJsonObject>();
	Ledger->SetNumberField(TEXT("index"), 7);
	Ledger->SetStringField(TEXT("root"), Root);
	// An execute's receipt is compacted, a configure reply is not: neither shows the block.
	for (const TCHAR* Operation : {TEXT("execute"), TEXT("configure")})
	{
		for (const bool bSuccess : {true, false})
		{
			TSharedPtr<FJsonObject> Receipt = MakeShared<FJsonObject>();
			Receipt->SetStringField(TEXT("operation"), Operation);
			Receipt->SetBoolField(TEXT("success"), bSuccess);
			Receipt->SetStringField(TEXT("kept"), TEXT("yes"));
			Receipt->SetObjectField(TEXT("ledger"), Ledger);
			const TSharedPtr<FJsonObject> Result = FMcpJsonRpc::BuildToolResult(bSuccess, TEXT("Done."), Receipt, bSuccess ? FString() : FString(TEXT("FAILED")));
			const TSharedPtr<FJsonObject> Shown = Result->GetObjectField(TEXT("structuredContent"));
			TestTrue(FString::Printf(TEXT("%s: the reply is there without the block"), Operation), Shown->HasField(TEXT("kept")) && !Shown->HasField(TEXT("ledger")));
			TestEqual(FString::Printf(TEXT("%s: a compacted reply does not repeat the operation asked for"), Operation), Shown->HasField(TEXT("operation")), FCString::Strcmp(Operation, TEXT("configure")) == 0);
			TestFalse(FString::Printf(TEXT("%s: nor does its text name the root"), Operation), Result->GetArrayField(TEXT("content"))[0]->AsObject()->GetStringField(TEXT("text")).Contains(Root));
			TestEqual(FString::Printf(TEXT("%s: the client gets it in _meta"), Operation),
				Result->GetObjectField(TEXT("_meta"))->GetObjectField(TEXT("dev.enginewire/ledger"))->GetStringField(TEXT("root")), Root);
			TestTrue(FString::Printf(TEXT("%s: the receipt itself keeps it"), Operation), Receipt->HasField(TEXT("ledger")));
		}
	}
	TestFalse(TEXT("a reply with no block has no _meta"), FMcpJsonRpc::BuildToolResult(true, TEXT("ok"), MakeShared<FJsonObject>(), FString())->HasField(TEXT("_meta")));
	return true;
}

#endif
