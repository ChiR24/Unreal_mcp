// McpPathGateSoundAllTests.cpp — manage_audio stop_sound, pause_sound and resume_sound with all act on every sound the
// editor and a running game play, the components of other teams' actors among them, and count them: a caller held to
// content paths paused or stopped another team's sounds and learned how many there were. The gate now refuses all to such
// a caller before anything is queued; its own sound, named by soundPath, and the owner's all are not refused.

#include "Core/Security/McpPrequeueGate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/McpTestFixtures.h"
#include "Tests/PathGate/McpPathGateFixture.h"

namespace McpPathGateSoundAll
{
// The gate's answer to Caller asking manage_audio Action with Payload: by the capability the server resolved (native
// execute, a script step), or by the parent tool and the payload's action (the bridge).
FString SoundCode(const FMcpCapabilityPrincipal& Caller, const TCHAR* Action, const TSharedPtr<FJsonObject>& Payload, bool bNative)
{
	FMcpPrequeueRequest Request;
	Request.Principal = &Caller;
	Request.Payload = Payload;
	if (bNative)
	{
		Request.CapabilityId = TEXT("manage_audio.stop_sound");
		Request.ResolvedAction = Action;
	}
	else
	{
		// As the bridge asks once it has made the payload's subAction its action (McpConnectionManagerAuthority.cpp).
		const TSharedPtr<FJsonObject> Bridged = MakeShared<FJsonObject>(*Payload);
		Bridged->SetStringField(TEXT("subAction"), Action);
		Request.Payload = Bridged;
		Request.DispatchAction = TEXT("manage_audio");
	}
	const FMcpAuthorizationDecision Decision =
		McpCapabilityAuthorization::CheckHeldCallers(*Request.Principal, McpPrequeueGate::ResolveDemand(Request));
	return Decision.bAllowed ? FString(TEXT("allowed")) : Decision.ErrorCode;
}
} // namespace McpPathGateSoundAll

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateSoundAllTest, "EngineWire.PathGate.SoundAll",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPathGateSoundAllTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateSoundAll;
	FMcpPathGateFixture Fixture;
	FMcpCapabilityPrincipal Owner = Fixture.A;
	Owner.AllowedPathPrefixes.Reset();
	const FString Refused = TEXT("PATH_NOT_PERMITTED");
	const FString Allowed = TEXT("allowed");
	const FString OwnSound = Fixture.TeamA + TEXT("/S_Own");
	for (const TCHAR* Action : {TEXT("stop_sound"), TEXT("pause_sound"), TEXT("resume_sound")})
	{
		const TSharedPtr<FJsonObject> Every = McpTestFields({ { TEXT("action"), Action }, { TEXT("soundPath"), OwnSound } });
		Every->SetBoolField(TEXT("all"), true);
		TestEqual(FString::Printf(TEXT("%s with all is refused to a held caller (native)"), Action), SoundCode(Fixture.A, Action, Every, true), Refused);
		TestEqual(FString::Printf(TEXT("%s with all, on the bridge"), Action), SoundCode(Fixture.A, Action, Every, false), Refused);
		TestEqual(FString::Printf(TEXT("%s with all, for the owner"), Action), SoundCode(Owner, Action, Every, true), Allowed);
		Every->SetBoolField(TEXT("all"), false);
		TestEqual(FString::Printf(TEXT("positive control: %s of its own sound"), Action), SoundCode(Fixture.A, Action, Every, true), Allowed);
		TestEqual(FString::Printf(TEXT("positive control: %s of its own sound, on the bridge"), Action), SoundCode(Fixture.A, Action, Every, false), Allowed);
	}
	return true;
}
#endif
