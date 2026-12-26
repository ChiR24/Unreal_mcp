#include "Foundation/McpIdempotencyLedger.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "Misc/AutomationTest.h"

#include <atomic>

namespace
{
const TCHAR* const IdemWriterPrincipal = TEXT("scoped:qawriter");
const TCHAR* const IdemImportCapability = TEXT("asset.import_asset");
const TCHAR* const IdemReceiptJson = TEXT("{\"success\":true,\"capabilityId\":\"asset.import_asset\"}");
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpIdempotencyLedgerReplayTest,
	"EngineWire.Foundation.IdempotencyLedger.Replay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpIdempotencyLedgerReplayTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpIdempotencyLedger Ledger;
	Ledger.Reset();

	FString Slot;
	FString Replay;

	TestEqual(TEXT("first execution claims the slot"),
		Ledger.Begin(IdemWriterPrincipal, IdemImportCapability, TEXT("k1"), TEXT("fp-a"), Slot, Replay),
		EMcpIdempotencyOutcome::First);

	// A duplicate arriving before the first finishes must NOT become a second
	// dispatch; that is the mutation this ledger exists to prevent.
	FString OtherSlot;
	TestEqual(TEXT("concurrent duplicate is in-flight"),
		Ledger.Begin(IdemWriterPrincipal, IdemImportCapability, TEXT("k1"), TEXT("fp-a"), OtherSlot, Replay),
		EMcpIdempotencyOutcome::InFlight);

	Ledger.Complete(Slot, IdemReceiptJson);

	TestEqual(TEXT("identical retry replays"),
		Ledger.Begin(IdemWriterPrincipal, IdemImportCapability, TEXT("k1"), TEXT("fp-a"), OtherSlot, Replay),
		EMcpIdempotencyOutcome::Replay);
	TestEqual(TEXT("the recorded receipt is returned verbatim"), Replay, FString(IdemReceiptJson));

	// An empty key opts out entirely, so a capability that never supplies one
	// keeps its existing behaviour and costs no ledger entry.
	Ledger.Reset();
	TestEqual(TEXT("an empty key disables dedup"),
		Ledger.Begin(IdemWriterPrincipal, IdemImportCapability, TEXT(""), TEXT("fp-a"), Slot, Replay),
		EMcpIdempotencyOutcome::Disabled);
	TestEqual(TEXT("a disabled request stores nothing"), Ledger.GetEntryCount(), 0);

	Ledger.Reset();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpLedgerConcurrentDuplicateTest,
	"EngineWire.Foundation.IdempotencyLedger.ConcurrentDuplicateAdmitsExactlyOne",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Two clients (or one that retries) arriving at the same instant, on threads of their own: one owns the key.
bool FMcpLedgerConcurrentDuplicateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpIdempotencyLedger Ledger;
	constexpr int32 ThreadNum = 8;
	std::atomic<int32> FirstCount{0};
	TArray<TFuture<void>> Racers;
	for (int32 Index = 0; Index < ThreadNum; ++Index)
	{
		Racers.Add(Async(EAsyncExecution::Thread, [&FirstCount, &Ledger]()
		{
			FString Slot;
			FString Replay;
			if (Ledger.Begin(IdemWriterPrincipal, IdemImportCapability, TEXT("raced"), TEXT("fp-a"), Slot, Replay) ==
				EMcpIdempotencyOutcome::First)
			{
				++FirstCount;
			}
		}));
	}
	for (TFuture<void>& Racer : Racers)
	{
		Racer.Wait();
	}
	TestEqual(TEXT("exactly one racer owns the mutation slot"), FirstCount.load(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpIdempotencyLedgerConflictTest,
	"EngineWire.Foundation.IdempotencyLedger.Conflict",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpIdempotencyLedgerConflictTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpIdempotencyLedger Ledger;
	Ledger.Reset();

	FString Slot;
	FString Replay;
	Ledger.Begin(IdemWriterPrincipal, IdemImportCapability, TEXT("k1"), TEXT("fp-a"), Slot, Replay);
	Ledger.Complete(Slot, IdemReceiptJson);

	FString ClashSlot;
	FString ClashReplay;
	TestEqual(TEXT("a key reused with different params conflicts"),
		Ledger.Begin(IdemWriterPrincipal, IdemImportCapability, TEXT("k1"), TEXT("fp-DIFFERENT"), ClashSlot, ClashReplay),
		EMcpIdempotencyOutcome::Conflict);
	// A caller that guessed another caller's key must not learn what it produced.
	TestTrue(TEXT("a conflict leaks no recorded receipt"), ClashReplay.IsEmpty());

	// Principal and capability are bound into the digest, so the same key is a
	// different slot for a different principal or a different capability.
	FString IsolatedSlot;
	FString IsolatedReplay;
	TestEqual(TEXT("another principal is isolated"),
		Ledger.Begin(TEXT("scoped:other"), IdemImportCapability, TEXT("k1"), TEXT("fp-a"), IsolatedSlot, IsolatedReplay),
		EMcpIdempotencyOutcome::First);
	TestEqual(TEXT("another capability is isolated"),
		Ledger.Begin(IdemWriterPrincipal, TEXT("asset.delete_asset"), TEXT("k1"), TEXT("fp-a"), IsolatedSlot, IsolatedReplay),
		EMcpIdempotencyOutcome::First);

	Ledger.Reset();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpIdempotencyLedgerFailureTest,
	"EngineWire.Foundation.IdempotencyLedger.FailuresAreNeverCached",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpIdempotencyLedgerFailureTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpIdempotencyLedger Ledger;
	Ledger.Reset();

	FString Slot;
	FString Replay;
	Ledger.Begin(IdemWriterPrincipal, IdemImportCapability, TEXT("k1"), TEXT("fp-a"), Slot, Replay);

	// A failed execution must leave nothing behind, or one transient bridge
	// error would be frozen into a replayed error for the whole TTL.
	Ledger.Abandon(Slot);
	TestEqual(TEXT("abandon drops the entry"), Ledger.GetEntryCount(), 0);

	FString RetrySlot;
	TestEqual(TEXT("the key stays retryable after a failure"),
		Ledger.Begin(IdemWriterPrincipal, IdemImportCapability, TEXT("k1"), TEXT("fp-a"), RetrySlot, Replay),
		EMcpIdempotencyOutcome::First);

	Ledger.Reset();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpIdempotencyLedgerExpiryTest,
	"EngineWire.Foundation.IdempotencyLedger.TtlAndCap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpIdempotencyLedgerExpiryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpIdempotencyLedger Ledger;
	Ledger.Reset();

	double FakeNow = 1000.0;
	Ledger.SetClockForTests([&FakeNow]() { return FakeNow; });

	FString Slot;
	FString Replay;
	Ledger.Begin(IdemWriterPrincipal, IdemImportCapability, TEXT("k1"), TEXT("fp-a"), Slot, Replay);
	Ledger.Complete(Slot, IdemReceiptJson);

	FakeNow += FMcpIdempotencyLedger::TtlSeconds - 1.0;
	FString Probe;
	TestEqual(TEXT("still replays just inside the TTL"),
		Ledger.Begin(IdemWriterPrincipal, IdemImportCapability, TEXT("k1"), TEXT("fp-a"), Probe, Replay),
		EMcpIdempotencyOutcome::Replay);

	FakeNow += 2.0;
	TestEqual(TEXT("expires past the TTL"),
		Ledger.Begin(IdemWriterPrincipal, IdemImportCapability, TEXT("k1"), TEXT("fp-a"), Probe, Replay),
		EMcpIdempotencyOutcome::First);

	// Bounded growth: the completed population never exceeds MaxEntries.
	Ledger.Reset();
	Ledger.SetClockForTests([&FakeNow]() { return FakeNow; });
	for (int32 Index = 0; Index < FMcpIdempotencyLedger::MaxEntries + 8; ++Index)
	{
		FString LoopSlot;
		FString LoopReplay;
		const FString Key = FString::Printf(TEXT("key-%d"), Index);
		Ledger.Begin(IdemWriterPrincipal, IdemImportCapability, *Key, TEXT("fp"), LoopSlot, LoopReplay);
		Ledger.Complete(LoopSlot, IdemReceiptJson);
	}
	TestEqual(TEXT("the ledger stays bounded at the cap"),
		Ledger.GetEntryCount(), FMcpIdempotencyLedger::MaxEntries);

	// Oldest-completed-first: the earliest keys are the ones that went.
	FString EvictedSlot;
	FString EvictedReplay;
	TestEqual(TEXT("the oldest completed entry was evicted"),
		Ledger.Begin(IdemWriterPrincipal, IdemImportCapability, TEXT("key-0"), TEXT("fp"), EvictedSlot, EvictedReplay),
		EMcpIdempotencyOutcome::First);
	Ledger.Abandon(EvictedSlot);

	FString SurvivorSlot;
	FString SurvivorReplay;
	const FString Newest = FString::Printf(TEXT("key-%d"), FMcpIdempotencyLedger::MaxEntries + 7);
	TestEqual(TEXT("the newest completed entry survived"),
		Ledger.Begin(IdemWriterPrincipal, IdemImportCapability, *Newest, TEXT("fp"), SurvivorSlot, SurvivorReplay),
		EMcpIdempotencyOutcome::Replay);

	Ledger.Reset();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpIdempotencyLedgerSecrecyTest,
	"EngineWire.Foundation.IdempotencyLedger.KeyIsNeverRetained",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpIdempotencyLedgerSecrecyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// The slot is the only thing the ledger keeps, so proving the raw key does
	// not appear in it is what keeps a key out of logs and evidence files.
	const TCHAR* const SecretKey = TEXT("super-secret-key-value");
	const FString Slot = FMcpIdempotencyLedger::ComputeSlot(IdemWriterPrincipal, IdemImportCapability, SecretKey);
	TestFalse(TEXT("the slot never contains the raw key"), Slot.Contains(SecretKey));
	TestEqual(TEXT("the slot is a SHA-256 hex digest"), Slot.Len(), 64);

	const FString Repeat = FMcpIdempotencyLedger::ComputeSlot(IdemWriterPrincipal, IdemImportCapability, SecretKey);
	TestEqual(TEXT("the digest is stable"), Slot, Repeat);

	const FString Different = FMcpIdempotencyLedger::ComputeSlot(TEXT("scoped:other"), IdemImportCapability, SecretKey);
	TestNotEqual(TEXT("a different principal yields a different slot"), Slot, Different);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpIdempotencyLedgerSlotEncodingTest,
	"EngineWire.Foundation.IdempotencyLedger.SlotEncodingMatchesKnownAnswers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpIdempotencyLedgerSlotEncodingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// Vectors computed with an external sha256sum over the canonical length-prefixed
	// preimage bytes, so they are known answers the implementation did not produce:
	// a change of encoding turns this test red.
	// sha256("15:scoped:qawriter18:asset.import_asset15:client-key-0001")
	const FString Typical = FMcpIdempotencyLedger::ComputeSlot(
		TEXT("scoped:qawriter"), TEXT("asset.import_asset"), TEXT("client-key-0001"));
	TestEqual(TEXT("the canonical vector matches its known answer"),
		Typical,
		FString(TEXT("14190f6efc7cd729e4658414cfa430c59f2c3b8e0e37f3d8ad3571c61dcfa1e5")));

	// The boundary-shift pair. Under the old single-space separator both preimages
	// were "p c k", so these two DISTINCT scopes shared one slot - and a space is a
	// legal character in an operator-configured scoped-token profile, which made the
	// native surface the reachable one. Length prefixes separate them.
	// sha256("3:p c1:k1:x") and sha256("1:p3:c k1:x")
	const FString ShiftedLeft = FMcpIdempotencyLedger::ComputeSlot(TEXT("p c"), TEXT("k"), TEXT("x"));
	TestEqual(TEXT("a space-bearing principal matches its known answer"),
		ShiftedLeft,
		FString(TEXT("f270ca82affdbdc185837d23aabcdb5f1e9f8ef00dcd10711b6508a9cd5b1ad6")));

	const FString ShiftedRight = FMcpIdempotencyLedger::ComputeSlot(TEXT("p"), TEXT("c k"), TEXT("x"));
	TestEqual(TEXT("a space-bearing capability matches its known answer"),
		ShiftedRight,
		FString(TEXT("06bd91f8cd81eb5efe434332021c70925320c056150ee133944238aa994d4986")));

	TestNotEqual(TEXT("the boundary-shifted pair no longer collides"), ShiftedLeft, ShiftedRight);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
