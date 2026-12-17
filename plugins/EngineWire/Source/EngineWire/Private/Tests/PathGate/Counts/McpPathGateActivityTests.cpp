#include "Tests/PathGate/McpPathGateFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "MCP/Ledger/McpReceiptLedger.h"
#include "MCP/Resources/McpResourceCatalog.h"
#include "MCP/Resources/McpResourceReadContent.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateActivityTest, "EngineWire.PathGate.ActivityCounts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateActivity
{
// The data of a resource as a caller with these prefixes reads it (none: the owner).
TSharedPtr<FJsonObject> Read(const FString& Uri, const TArray<FString>& Prefixes)
{
	const FString Text = McpResourceRead::BuildReadBody(Uri, McpInitialResourceRevision, Prefixes).Text;
	TSharedPtr<FJsonObject> Root;
	const TSharedPtr<FJsonObject>* Data = nullptr;
	return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) && Root.IsValid() &&
			Root->TryGetObjectField(TEXT("data"), Data)
		? *Data
		: MakeShared<FJsonObject>();
}

TSharedPtr<FJsonObject> Field(const TSharedPtr<FJsonObject>& Object, const TCHAR* Name)
{
	const TSharedPtr<FJsonObject>* Found = nullptr;
	return Object.IsValid() && Object->TryGetObjectField(Name, Found) ? *Found : MakeShared<FJsonObject>();
}
} // namespace McpPathGateActivity

// How many requests every caller made, the last of them and the sessions open are what a caller held to paths cannot
// be told: ue://health gives it readiness alone, ue://automation-bridge no in-flight count or session summary, and its
// receipts' ledger block the params nonce alone (the log's index, size and root count every call). The owner reads them all.
bool FMcpPathGateActivityTest::RunTest(const FString&)
{
	using namespace McpPathGateActivity;
	const TArray<FString> TeamA = {TEXT("/Game/TeamA")};

	const TSharedPtr<FJsonObject> OwnerHealth = Read(McpResourceCatalog::HealthUri(), {});
	const TSharedPtr<FJsonObject> HeldHealth = Read(McpResourceCatalog::HealthUri(), TeamA);
	TestTrue(TEXT("the owner's health has its diagnostics, session and metrics"), OwnerHealth->HasField(TEXT("diagnostics")) &&
		OwnerHealth->HasField(TEXT("currentSession")) && OwnerHealth->HasField(TEXT("metricsExposition")));
	TestTrue(TEXT("a held caller's health has readiness"), Field(HeldHealth, TEXT("readiness"))->HasField(TEXT("ready")));
	for (const TCHAR* Counted : {TEXT("diagnostics"), TEXT("previousSession"), TEXT("currentSession"), TEXT("metricsExposition")})
	{
		TestFalse(FString::Printf(TEXT("a held caller's health has no %s"), Counted), HeldHealth->HasField(Counted));
	}

	const FString Bridge = TEXT("ue://automation-bridge");
	const TSharedPtr<FJsonObject> OwnerBridge = Read(Bridge, {});
	const TSharedPtr<FJsonObject> HeldBridge = Read(Bridge, TeamA);
	TestTrue(TEXT("the owner's bridge status counts requests in flight and has the session"),
		Field(OwnerBridge, TEXT("summary"))->HasField(TEXT("pendingRequests")) && OwnerBridge->HasField(TEXT("currentSession")));
	TestTrue(TEXT("a held caller's bridge status still says whether it listens"), HeldBridge->HasField(TEXT("listening")));
	TestFalse(TEXT("a held caller's bridge status counts no requests in flight"),
		Field(HeldBridge, TEXT("summary"))->HasField(TEXT("pendingRequests")));
	TestFalse(TEXT("a held caller's bridge status has no session summary"),
		HeldBridge->HasField(TEXT("currentSession")) || HeldBridge->HasField(TEXT("previousSession")));

	const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EngineWire"), TEXT("LedgerTest"), FGuid::NewGuid().ToString());
	FMcpReceiptLedger& Ledger = FMcpReceiptLedger::Get();
	Ledger.SetDirectoryForTests(Dir);
	ON_SCOPE_EXIT
	{
		Ledger.SetDirectoryForTests(FString());
		IFileManager::Get().DeleteDirectory(*Dir, false, true);
	};
	const TSharedPtr<FJsonObject> HeldReceipt = MakeShared<FJsonObject>();
	const TSharedPtr<FJsonObject> OwnerReceipt = MakeShared<FJsonObject>();
	McpLedgerRecord(TEXT("system_control.verify_ledger"), TEXT("teama"), MakeShared<FJsonObject>(), TEXT("refused"), HeldReceipt, true);
	McpLedgerRecord(TEXT("system_control.verify_ledger"), TEXT("owner"), MakeShared<FJsonObject>(), TEXT("ok"), OwnerReceipt, false);
	const TSharedPtr<FJsonObject> HeldLedger = Field(HeldReceipt, TEXT("ledger"));
	const TSharedPtr<FJsonObject> OwnerLedger = Field(OwnerReceipt, TEXT("ledger"));
	TestTrue(TEXT("a held caller's receipt keeps its params nonce"), HeldLedger->HasField(TEXT("paramsNonce")));
	TestFalse(TEXT("a held caller's receipt names no place, size or root of the log"),
		HeldLedger->HasField(TEXT("index")) || HeldLedger->HasField(TEXT("size")) || HeldLedger->HasField(TEXT("root")));
	TestTrue(TEXT("the owner's receipt names where the log stands"), OwnerLedger->HasField(TEXT("index")) &&
		OwnerLedger->HasField(TEXT("size")) && OwnerLedger->HasField(TEXT("root")) && OwnerLedger->HasField(TEXT("paramsNonce")));
	TestEqual(TEXT("the held call is still logged"), Ledger.Head().Size, static_cast<int64>(2));
	return true;
}
#endif
