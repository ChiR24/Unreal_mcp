// McpPathGatePlaySeparateTests.cpp — control_editor play with separateProcesses starts game processes that load the
// level and content from disk, so it refused while any package in the editor was unsaved and counted them all: a caller
// held to content paths learned whether, and how many, packages other callers had left unsaved, and could not play
// until they saved. The gate now refuses that parameter to such a caller before anything is queued, the same answer
// whatever others leave unsaved; Play in the editor process, and the owner's separate processes, are not refused.

#include "Core/Security/McpPrequeueGate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/McpTestFixtures.h"
#include "Tests/PathGate/McpPathGateFixture.h"

namespace McpPathGatePlaySeparate
{
// The gate's answer to Caller asking control_editor play with Payload: by the capability the server resolved (native
// execute, a script step), or by the parent tool and the payload's action (the bridge).
FString PlayCode(const FMcpCapabilityPrincipal& Caller, const TSharedPtr<FJsonObject>& Payload, bool bNative)
{
	FMcpPrequeueRequest Request;
	Request.Principal = &Caller;
	Request.Payload = Payload;
	if (bNative)
	{
		Request.CapabilityId = TEXT("control_editor.play");
		Request.ResolvedAction = TEXT("play");
	}
	else
	{
		// As the bridge asks once it has made the payload's subAction its action (McpConnectionManagerAuthority.cpp).
		const TSharedPtr<FJsonObject> Bridged = MakeShared<FJsonObject>(*Payload);
		Bridged->SetStringField(TEXT("subAction"), Payload->GetStringField(TEXT("action")));
		Request.Payload = Bridged;
		Request.DispatchAction = TEXT("control_editor");
	}
	const FMcpAuthorizationDecision Decision =
		McpCapabilityAuthorization::CheckHeldCallers(*Request.Principal, McpPrequeueGate::ResolveDemand(Request));
	return Decision.bAllowed ? FString(TEXT("allowed")) : Decision.ErrorCode;
}
} // namespace McpPathGatePlaySeparate

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGatePlaySeparateTest, "EngineWire.PathGate.PlaySeparateProcesses",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPathGatePlaySeparateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGatePlaySeparate;
	FMcpPathGateFixture Fixture;
	FMcpCapabilityPrincipal Owner = Fixture.A;
	Owner.AllowedPathPrefixes.Reset();
	const FString Refused = TEXT("PATH_NOT_PERMITTED");
	const FString Allowed = TEXT("allowed");
	const TSharedPtr<FJsonObject> Separate = McpTestFields({ { TEXT("action"), TEXT("play") }, { TEXT("netMode"), TEXT("listen_server") } });
	Separate->SetBoolField(TEXT("separateProcesses"), true);
	TestEqual(TEXT("separateProcesses is refused to a held caller (native)"), PlayCode(Fixture.A, Separate, true), Refused);
	TestEqual(TEXT("and on the bridge"), PlayCode(Fixture.A, Separate, false), Refused);
	TestEqual(TEXT("the owner may play in processes of its own"), PlayCode(Owner, Separate, true), Allowed);
	Separate->SetBoolField(TEXT("separateProcesses"), false);
	TestEqual(TEXT("positive control: separateProcesses false asks for nothing"), PlayCode(Fixture.A, Separate, true), Allowed);
	const TSharedPtr<FJsonObject> InEditor = McpTestFields({ { TEXT("action"), TEXT("play") }, { TEXT("netMode"), TEXT("listen_server") } });
	TestEqual(TEXT("positive control: networked Play in the editor process is not refused"), PlayCode(Fixture.A, InEditor, true), Allowed);
	TestEqual(TEXT("nor on the bridge"), PlayCode(Fixture.A, InEditor, false), Allowed);
	return true;
}
#endif
