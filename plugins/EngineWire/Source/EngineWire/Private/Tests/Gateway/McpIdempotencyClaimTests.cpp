// McpIdempotencyClaimTests.cpp — a retry under an idempotency key is answered by the key's earlier call before the
// editor's state is judged (McpNativeGatewayIdempotency.cpp): the state refusal validation put off reaches only a call
// that would run now, and leaves its key free.

#include "Testing/McpIsolatedTest.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Execute/McpNativeGatewayValidation.h"
#include "Foundation/McpIdempotencyLedger.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpIdempotencyClaimEditorStateTest,
	"EngineWire.Gateway.IdempotencyClaim.EditorState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpIdempotencyClaimEditorStateTest::RunTest(const FString& Parameters)
{
	if (!McpRequireIsolatedTest(*this)) return false;
	FMcpIdempotencyLedger& Ledger = FMcpIdempotencyLedger::Get();
	Ledger.Reset();
	const FString Principal = TEXT("scoped:claimtest");
	const FString Fingerprint = TEXT("fp-settle");
	auto CodeOf = [](const TSharedPtr<FJsonObject>& Receipt)
	{
		FString Code;
		if (Receipt.IsValid()) Receipt->TryGetStringField(TEXT("errorCode"), Code);
		return Code;
	};

	FMcpGatewayExecutePlan Plan;
	Plan.CapabilityId = TEXT("control_actor.settle_physics");
	FMcpReceiptContext First;
	First.IdempotencyId = TEXT("settle-1");
	First.CorrelationId = TEXT("corr-first");
	TestFalse(TEXT("a first call with the editor free runs"), McpClaimIdempotencyKey(Principal, Fingerprint, Plan, First).IsValid());
	TestFalse(TEXT("and holds its key"), First.IdempotencySlot.IsEmpty());

	// The settle simulates, so Play runs while it does: a retry then meets the state refusal validation put off.
	Plan.EditorStateRefusal = McpBuildErrorReceipt(Plan.CapabilityId,
		McpValidationError(TEXT("EDITOR_STATE_MISMATCH"), TEXT("Runs only outside Play.")), First, nullptr);
	FMcpReceiptContext Retry;
	Retry.IdempotencyId = First.IdempotencyId;
	Retry.CorrelationId = TEXT("corr-retry");
	TestEqual(TEXT("a retry while the first call runs is told the key is executing"),
		CodeOf(McpClaimIdempotencyKey(Principal, Fingerprint, Plan, Retry)), FString(TEXT("IDEMPOTENCY_CONFLICT")));
	TestTrue(TEXT("and claims nothing"), Retry.IdempotencySlot.IsEmpty());

	Ledger.Complete(First.IdempotencySlot, TEXT("{\"success\":true,\"correlationId\":\"corr-first\"}"));
	const TSharedPtr<FJsonObject> Replayed = McpClaimIdempotencyKey(Principal, Fingerprint, Plan, Retry);
	bool bReplayed = false;
	FString From;
	TestTrue(TEXT("a retry once it ended is replayed though Play runs"),
		Replayed.IsValid() && Replayed->TryGetBoolField(TEXT("replayed"), bReplayed) && bReplayed);
	TestTrue(TEXT("naming the first call"), Replayed.IsValid() && Replayed->TryGetStringField(TEXT("replayedFrom"), From) && From == TEXT("corr-first"));

	FMcpReceiptContext Fresh;
	Fresh.IdempotencyId = TEXT("settle-2");
	TestEqual(TEXT("a new key while Play runs gets the state refusal"),
		CodeOf(McpClaimIdempotencyKey(Principal, Fingerprint, Plan, Fresh)), FString(TEXT("EDITOR_STATE_MISMATCH")));
	TestTrue(TEXT("holding no slot"), Fresh.IdempotencySlot.IsEmpty());
	FString Slot;
	FString Receipt;
	TestEqual(TEXT("and its key stays free"), Ledger.Begin(Principal, Plan.CapabilityId, Fresh.IdempotencyId, Fingerprint, Slot, Receipt),
		EMcpIdempotencyOutcome::First);

	Ledger.Reset();
	return true;
}

#endif
