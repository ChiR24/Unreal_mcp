#include "Core/Security/McpPrequeueGate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/McpTestFixtures.h"
#include "Core/Security/McpConsentLedger.h"
#include "Misc/AutomationTest.h"
#include "Foundation/McpPrincipalQuota.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"

// Regression tests for the pre-queue gate.
//
// The gate previously had NO tests at all, so deleting its central security
// claims broke nothing. Two of these cases are the exact bypasses a review
// found: a decoy `payload.action` that steered the required scope away from the
// action actually dispatched, and a `/Content` alias that walked past path
// confinement and was rooted at `/Game` afterwards by the handler.
//
// Every negative assertion is paired with a positive control so it cannot pass
// vacuously (for example by refusing everything).

namespace
{
FMcpPrequeueRequest MakeGateRequest(const FString& DispatchAction, const TSharedPtr<FJsonObject>& InPayload)
{
	FMcpPrequeueRequest Request;
	Request.DispatchAction = DispatchAction;
	Request.Payload = InPayload;
	return Request;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpPrequeueGateDemandTest,
	"EngineWire.Foundation.PrequeueGate.Demand",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPrequeueGateDemandTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Without a loaded catalogue every demand degrades to Admin and the cases
	// below would pass for the wrong reason.
	if (!TestTrue(TEXT("capability store is ready"), FMcpCapabilityStore::Get().IsReady()))
	{
		return false;
	}

	// BLOCKER 1 REGRESSION — a decoy `payload.action` must not steer the demand.
	// `console_command` is write-scoped; `find_by_class` is read-scoped. The
	// dispatcher resolves subAction, so the gate must too.
	{
		const FMcpCapabilityDemand Honest = McpPrequeueGate::ResolveDemand(MakeGateRequest(
			TEXT("system_control"), McpTestFields({ { TEXT("subAction"), TEXT("console_command") } })));
		TestTrue(TEXT("positive control: console_command demands write"),
			Honest.RequiredScope == EMcpCapabilityScope::Write);

		const FMcpCapabilityDemand Decoyed = McpPrequeueGate::ResolveDemand(MakeGateRequest(
			TEXT("system_control"),
			McpTestFields({ { TEXT("subAction"), TEXT("console_command") },
					  { TEXT("action"), TEXT("find_by_class") },
					  { TEXT("command"), TEXT("obliterate") } })));
		TestTrue(TEXT("a decoy payload.action does NOT downgrade the required scope"),
			Decoyed.RequiredScope == EMcpCapabilityScope::Write);
		TestTrue(TEXT("the decoy does not replace the resolved capability"),
			Decoyed.CapabilityId == Honest.CapabilityId);
	}

	// An action with no catalogue match demands Admin.
	{
		const FMcpCapabilityDemand Demand = McpPrequeueGate::ResolveDemand(MakeGateRequest(
			TEXT("system_control"), McpTestFields({ { TEXT("subAction"), TEXT("no_such_action_xyz") } })));
		TestTrue(TEXT("unknown action demands admin"),
			Demand.RequiredScope == EMcpCapabilityScope::Admin);
	}

	// Ambiguity raises the bar: `delete_node` is destructive on manage_blueprint
	// and write on manage_asset, so an unnarrowed resolve must take destructive.
	{
		const FMcpCapabilityDemand Ambiguous = McpPrequeueGate::ResolveDemand(
			MakeGateRequest(FString(), McpTestFields({ { TEXT("subAction"), TEXT("delete_node") } })));
		TestTrue(TEXT("strictest scope wins across ambiguous candidates"),
			Ambiguous.RequiredScope == EMcpCapabilityScope::Destructive);

		const FMcpCapabilityDemand Narrowed = McpPrequeueGate::ResolveDemand(MakeGateRequest(
			TEXT("manage_asset"), McpTestFields({ { TEXT("subAction"), TEXT("delete_node") } })));
		TestTrue(TEXT("positive control: narrowing to the real parent keeps its own scope"),
			Narrowed.RequiredScope == EMcpCapabilityScope::Write);
	}

	// BLOCKER 1 REGRESSION — narrowing that matches nothing must fail closed
	// rather than fall back to the un-narrowed candidate list.
	{
		const FMcpCapabilityDemand Demand = McpPrequeueGate::ResolveDemand(MakeGateRequest(
			TEXT("manage_level"), McpTestFields({ { TEXT("subAction"), TEXT("delete_node") } })));
		TestTrue(TEXT("an action that does not belong to the named parent demands admin"),
			Demand.RequiredScope == EMcpCapabilityScope::Admin);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpPrequeueGatePathConfinementTest,
	"EngineWire.Foundation.PrequeueGate.PathConfinement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPrequeueGatePathConfinementTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpCapabilityAuthorization;

	const FMcpCapabilityPrincipal Confined =
		McpTestPrincipal(TEXT("scoped:gate-test"), { EMcpCapabilityScope::Destructive }, { TEXT("/Game/TeamA") });
	const FMcpCapabilityPrincipal Unconfined = McpTestPrincipal(TEXT("scoped:gate-test"), { EMcpCapabilityScope::Destructive });

	auto Allows = [&](const FMcpCapabilityPrincipal& Principal, const TSharedPtr<FJsonObject>& P)
	{
		return CheckPaths(Principal, CollectPayloadPaths(P, Principal.IsPathRestricted()).Paths).bAllowed;
	};

	// Positive controls first: confinement must still ADMIT what it should.
	TestTrue(TEXT("control: an in-prefix /Game path is allowed"),
		Allows(Confined, McpTestFields({ { TEXT("folderPath"), TEXT("/Game/TeamA/Sub") } })));
	TestTrue(TEXT("control: the prefix itself is allowed"),
		Allows(Confined, McpTestFields({ { TEXT("folderPath"), TEXT("/Game/TeamA") } })));
	TestTrue(TEXT("control: a /Content alias INSIDE the prefix is allowed"),
		Allows(Confined, McpTestFields({ { TEXT("folderPath"), TEXT("/Content/TeamA/Sub") } })));
	TestTrue(TEXT("control: a non-path scalar is not mistaken for a path"),
		Allows(Confined, McpTestFields({ { TEXT("actorName"), TEXT("SomeActor") } })));
	TestTrue(TEXT("control: an OS import path is not content-confined"),
		Allows(Confined, McpTestFields({ { TEXT("sourcePath"), TEXT("/home/dev/mesh.fbx") } })));
	TestTrue(TEXT("control: an unrestricted principal is unaffected"),
		Allows(Unconfined, McpTestFields({ { TEXT("folderPath"), TEXT("/Content/TeamB") } })));

	// BLOCKER 2 REGRESSION — every alias the handler would root at /Game/TeamB
	// must be refused for a principal confined to /Game/TeamA.
	TestFalse(TEXT("/Content alias is confined"),
		Allows(Confined, McpTestFields({ { TEXT("folderPath"), TEXT("/Content/TeamB") } })));
	TestFalse(TEXT("backslash /Content alias is confined"),
		Allows(Confined, McpTestFields({ { TEXT("folderPath"), TEXT("\\Content\\TeamB") } })));
	TestFalse(TEXT("lower-case /content alias is confined"),
		Allows(Confined, McpTestFields({ { TEXT("folderPath"), TEXT("/content/TeamB") } })));
	TestFalse(TEXT("bare relative path is confined"),
		Allows(Confined, McpTestFields({ { TEXT("folderPath"), TEXT("TeamB/Secret") } })));
	TestFalse(TEXT("bare single token under a path key is confined"),
		Allows(Confined, McpTestFields({ { TEXT("packagePath"), TEXT("Secret") } })));
	// A handler may root a relative value at / (Game/TeamB/X) or search the registry for it, so even one /Game/
	// would root inside the prefix names no single package and is refused.
	TestFalse(TEXT("a relative path is refused even when /Game/ would root it inside the prefix"),
		Allows(Confined, McpTestFields({ { TEXT("assetPath"), TEXT("TeamA/Thing") } })));
	TestFalse(TEXT("a relative Game/... path is refused"),
		Allows(Confined, McpTestFields({ { TEXT("assetPaths"), TEXT("Game/TeamB/BP_Target") } })));
	TestFalse(TEXT("doubled separators do not evade confinement"),
		Allows(Confined, McpTestFields({ { TEXT("folderPath"), TEXT("//Content//TeamB") } })));
	TestFalse(TEXT("traversal out of the prefix is refused"),
		Allows(Confined, McpTestFields({ { TEXT("folderPath"), TEXT("/Game/TeamA/../TeamB") } })));
	TestFalse(TEXT("a sibling prefix is not admitted by string prefix alone"),
		Allows(Confined, McpTestFields({ { TEXT("folderPath"), TEXT("/Game/TeamAOther") } })));

	// A nested path is collected exactly like a top-level one.
	{
		TSharedPtr<FJsonObject> Inner = McpTestFields({ { TEXT("folderPath"), TEXT("/Content/TeamB") } });
		TSharedPtr<FJsonObject> Outer = MakeShared<FJsonObject>();
		Outer->SetObjectField(TEXT("options"), Inner);
		TestFalse(TEXT("a nested /Content alias is confined"), Allows(Confined, Outer));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpPrequeueGateQuotaOrderTest,
	"EngineWire.Foundation.PrequeueGate.QuotaChargedLast",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPrequeueGateQuotaOrderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpPrincipalQuotaLedger::Get().Reset();

	// One request per minute, and a scope this principal does not hold.
	FMcpCapabilityPrincipal Principal = McpTestPrincipal(TEXT("scoped:gate-test"), { EMcpCapabilityScope::Read });
	Principal.Identity = TEXT("scoped:quota-order");
	Principal.MaxRequestsPerMinute = 1;

	FMcpPrequeueRequest Refused = MakeGateRequest(
		TEXT("manage_asset"), McpTestFields({ { TEXT("subAction"), TEXT("delete_asset") } }));
	Refused.Principal = &Principal;

	const FMcpAuthorizationDecision First = McpPrequeueGate::Authorize(Refused);
	TestFalse(TEXT("a destructive action is refused for a read principal"), First.bAllowed);
	const FMcpAuthorizationDecision Second = McpPrequeueGate::Authorize(Refused);
	TestTrue(TEXT("the second refusal is still a scope refusal, not a quota refusal"),
		Second.ErrorCode == First.ErrorCode);

	// The budget survived both refusals, so an authorized call still fits.
	FMcpPrequeueRequest Allowed = MakeGateRequest(
		TEXT("control_actor"), McpTestFields({ { TEXT("subAction"), TEXT("find_by_class") } }));
	Allowed.Principal = &Principal;
	TestTrue(TEXT("an authorized request still fits the unspent budget"),
		McpPrequeueGate::Authorize(Allowed).bAllowed);

	// ... and only now is the budget gone.
	const FMcpAuthorizationDecision Exhausted = McpPrequeueGate::Authorize(Allowed);
	TestFalse(TEXT("the next authorized request exceeds the quota"), Exhausted.bAllowed);
	TestTrue(TEXT("a quota refusal is retryable"), Exhausted.bRetryable);

	FMcpPrincipalQuotaLedger::Get().Reset();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpPrequeueGateReadDemandTest,
	"EngineWire.Foundation.PrequeueGate.PrimitiveReadDemand",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPrequeueGateReadDemandTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpPrincipalQuotaLedger::Get().Reset();

	const FMcpCapabilityPrincipal Reader = McpTestPrincipal(TEXT("scoped:gate-test"), { EMcpCapabilityScope::Read });
	const FMcpCapabilityPrincipal Writer = McpTestPrincipal(TEXT("scoped:gate-test"), { EMcpCapabilityScope::Write });
	const FMcpCapabilityPrincipal Confined =
		McpTestPrincipal(TEXT("scoped:gate-test"), { EMcpCapabilityScope::Read }, { TEXT("/Game/TeamA") });

	FMcpPrequeueRequest Request;
	Request.Principal = &Reader;
	TestTrue(TEXT("a read principal may run an MCP primitive"),
		McpPrequeueGate::AuthorizeRead(Request).bAllowed);

	// Exact-set semantics: write does NOT imply read, so a write-only token
	// cannot use primitives as a read channel.
	Request.Principal = &Writer;
	TestFalse(TEXT("a write-only principal may NOT read via an MCP primitive"),
		McpPrequeueGate::AuthorizeRead(Request).bAllowed);

	// A resource that addresses a content path is confined like any other path.
	Request.Principal = &Confined;
	Request.Payload = McpTestFields({ { TEXT("path"), TEXT("/Game/TeamA/Thing") } });
	TestTrue(TEXT("control: an in-prefix resource path is readable"),
		McpPrequeueGate::AuthorizeRead(Request).bAllowed);
	Request.Payload = McpTestFields({ { TEXT("path"), TEXT("/Game/TeamB/Secret") } });
	TestFalse(TEXT("an out-of-prefix resource path is refused"),
		McpPrequeueGate::AuthorizeRead(Request).bAllowed);

	FMcpPrincipalQuotaLedger::Get().Reset();
	return true;
}

// The native door accepts only a consent nonce describe (or the consent ask) minted for the capability: a made-up
// nonce was taken as fresh and a missing one as legacy. The WebSocket door, which has no describe, keeps the old rule.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpPrequeueGateConsentNonceTest,
	"EngineWire.Foundation.PrequeueGate.ConsentNonce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPrequeueGateConsentNonceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!TestTrue(TEXT("capability store is ready"), FMcpCapabilityStore::Get().IsReady()))
	{
		return false;
	}
	const FMcpCapabilityPrincipal Admin = McpTestPrincipal(TEXT("scoped:nonce-test"), { EMcpCapabilityScope::Admin });
	const FString Capability = TEXT("asset.delete");
	FMcpPrequeueRequest Request = MakeGateRequest(TEXT("manage_asset"),
		McpTestFields({ { TEXT("subAction"), TEXT("delete") }, { TEXT("path"), TEXT("/Game/NonceTest") } }));
	Request.Principal = &Admin;
	Request.CapabilityId = Capability;
	Request.RequestId = TEXT("nonce-test-request");
	Request.bRequireIssuedNonce = true;
	const auto With = [&Request, &Capability](const FString& Nonce)
	{
		TMap<FString, FString> Fields = { { TEXT("capability"), Capability }, { TEXT("acknowledge"), TEXT("elevated") } };
		if (!Nonce.IsEmpty())
		{
			Fields.Add(TEXT("nonce"), Nonce);
		}
		Request.Consent = McpTestFields(Fields);
		return McpPrequeueGate::Authorize(Request);
	};
	const FString NotIssued = TEXT("CONSENT_NOT_ISSUED");
	TestEqual(TEXT("a made-up nonce is refused"), With(TEXT("00000000-1111-2222-3333-444444444444")).ErrorCode, NotIssued);
	TestEqual(TEXT("a grant without a nonce is refused"), With(FString()).ErrorCode, NotIssued);
	TestEqual(TEXT("a nonce minted for another capability is refused"),
		With(FMcpConsentLedger::Get().Mint(TEXT("material.create_material"))).ErrorCode, NotIssued);
	const FString Minted = FMcpConsentLedger::Get().Mint(Capability);
	TestTrue(TEXT("control: a nonce minted for the capability passes"), With(Minted).bAllowed);
	TestEqual(TEXT("its replay is refused"), With(Minted).ErrorCode, FString(TEXT("CONSENT_REUSED")));
	McpPrequeueGate::RefundConsentForRequest(Request.RequestId);
	TestTrue(TEXT("a refunded nonce is issued again"), With(Minted).bAllowed);
	McpPrequeueGate::NoteDispatchStarted(Request.RequestId);
	McpPrequeueGate::RefundConsentForRequest(Request.RequestId);
	TestEqual(TEXT("a grant whose handler started stays spent after a failed reply"), With(Minted).ErrorCode,
		FString(TEXT("CONSENT_REUSED")));
	TestTrue(TEXT("a handler that vouches it changed nothing is told what to say"), McpPrequeueGate::RefundUnchangedConsent(Request.RequestId).Contains(TEXT("still holds")));
	TestTrue(TEXT("and hands the grant back"), With(Minted).bAllowed);
	McpPrequeueGate::NoteDispatchStarted(Request.RequestId);
	McpPrequeueGate::ForgetConsentForRequest(Request.RequestId);
	TestTrue(TEXT("nothing is said where no grant is left to hand back"), McpPrequeueGate::RefundUnchangedConsent(Request.RequestId).IsEmpty());
	TestEqual(TEXT("a grant whose call succeeded stays spent"), With(Minted).ErrorCode, FString(TEXT("CONSENT_REUSED")));
	McpPrequeueGate::ForgetConsentForRequest(Request.RequestId);

	// run_script asks only when destructive names a step. describe hands out its grant all the same and callers pass it
	// back, so a call that asks for none neither spends one nor is refused over it.
	FMcpPrequeueRequest Script = MakeGateRequest(TEXT("system_control"),
		McpTestFields({ { TEXT("subAction"), TEXT("run_script") }, { TEXT("script"), TEXT("(return 1)") } }));
	Script.Principal = &Admin;
	Script.CapabilityId = TEXT("system_control.run_script");
	Script.RequestId = TEXT("nonce-test-script");
	Script.bRequireIssuedNonce = true;
	TestTrue(TEXT("a script that lists nothing needs no grant"), McpPrequeueGate::Authorize(Script).bAllowed);
	Script.Consent = McpTestFields({ { TEXT("capability"), Script.CapabilityId }, { TEXT("acknowledge"), TEXT("elevated") },
		{ TEXT("nonce"), FMcpConsentLedger::Get().Mint(Script.CapabilityId) } });
	TestTrue(TEXT("and runs with one"), McpPrequeueGate::Authorize(Script).bAllowed);
	Script.Payload->SetArrayField(TEXT("destructive"), { MakeShared<FJsonValueString>(TEXT("control_actor.delete")) });
	TestTrue(TEXT("which is left for the script that lists a step"), McpPrequeueGate::Authorize(Script).bAllowed);
	TestEqual(TEXT("and spent by it"), McpPrequeueGate::Authorize(Script).ErrorCode, FString(TEXT("CONSENT_REUSED")));
	Script.Payload->RemoveField(TEXT("destructive"));
	TestTrue(TEXT("a spent grant does not stop a script that needs none"), McpPrequeueGate::Authorize(Script).bAllowed);
	Script.Payload->SetArrayField(TEXT("destructive"), { MakeShared<FJsonValueString>(TEXT("control_actor.delete")) });
	Script.Consent.Reset();
	TestEqual(TEXT("one that lists a step asks"), McpPrequeueGate::Authorize(Script).ErrorCode, FString(TEXT("CONSENT_REQUIRED")));
	McpPrequeueGate::ForgetConsentForRequest(Script.RequestId);
	McpPrequeueGate::ForgetRequestPrincipal(Script.RequestId);

	Request.bRequireIssuedNonce = false;
	TestTrue(TEXT("the WebSocket door keeps a grant without a nonce"), With(FString()).bAllowed);
	McpPrequeueGate::ForgetRequestPrincipal(Request.RequestId);
	FMcpPrincipalQuotaLedger::Get().Reset();
	return true;
}
#endif
