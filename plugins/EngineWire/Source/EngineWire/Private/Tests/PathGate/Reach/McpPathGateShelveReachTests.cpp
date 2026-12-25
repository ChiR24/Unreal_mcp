#include "Core/Swarm/McpSwarm.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Swarm/McpSwarmShelf.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Testing/McpIsolatedTest.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Tests/McpTestFixtures.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateShelveReachTest, "EngineWire.PathGate.ShelveReach",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateShelveReach
{
// system_control branch with Op on the branch Name, as Caller sends it (the caller kept under the call's id and made
// the running request's principal, as dispatch does).
FMcpCapturedResponse ShelveCall(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal& Caller, const TCHAR* Op, const FString& Name, const FString& Id)
{
	const TSharedPtr<FJsonObject> Payload = McpTestFields({ { TEXT("subAction"), TEXT("branch") }, { TEXT("op"), Op }, { TEXT("name"), Name } });
	McpPrequeueGate::RememberRequestPrincipal(Id, Caller);
	FMcpCapturedResponse Reply;
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Caller);
		Reply = McpCaptureResponse(Id, [&] { Bridge.RunHandlerInProcess(Id, TEXT("system_control"), Payload, nullptr); }, false);
	}
	McpPrequeueGate::ForgetRequestPrincipal(Id);
	return Reply;
}

// Caller's only log: the open branch Name, which changed each of Changed's friction from From to To.
void Opened(const FMcpCapabilityPrincipal& Caller, const FString& Name, const TArray<UPhysicalMaterial*>& Changed, const float From, const float To)
{
	McpSwarm::Logs().Remove(Caller.Identity);
	McpSwarm::FAgentLog& Log = McpSwarm::LogsOf(Caller.Identity).Last();
	Log.Branch = Name;
	for (UPhysicalMaterial* Material : Changed)
	{
		Material->Friction = From;
		McpSwarm::FTouched& Touched = Log.Touched.AddDefaulted_GetRef();
		Touched.Object = Material;
		Touched.Path = Material->GetPathName();
		Touched.Before = McpSwarm::Snapshot(*Material);
		Touched.Clock = McpSwarm::Now();
		Material->Friction = To;
	}
}
} // namespace McpPathGateShelveReach

// Shelving sets what a branch changed back to its value before. Team A's open branch that also changed Team B's material
// (a side effect of its own edit) is refused, leaving Team B's material as it is and naming it nowhere; Team A's branch
// over its own material alone shelves, and is discarded.
bool FMcpPathGateShelveReachTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!McpRequireIsolatedTest(*this)) return false;
	using namespace McpPathGateShelveReach;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("subsystem"), Bridge))
	{
		return false;
	}
	FMcpPathGateFixture Fixture;
	Fixture.A.Identity += FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UPhysicalMaterial* Mine = Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("PM_ShelveMine"));
	UPhysicalMaterial* Theirs = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_ShelveTheirs"));
	const TMap<FString, TArray<McpSwarm::FAgentLog>> Before = McpSwarm::Logs();
	const FString Name = TEXT("pg-shelve-reach");
	ON_SCOPE_EXIT
	{
		McpSwarm::DropShelf(Fixture.A.Identity, Name);
		McpSwarm::Logs() = Before;
	};

	Opened(Fixture.A, Name, {Mine, Theirs}, 0.25f, 0.75f);
	const FMcpCapturedResponse Outside = ShelveCall(*Bridge, Fixture.A, TEXT("shelve"), Name, TEXT("pg-shelve-reach-outside"));
	TestEqual(TEXT("Team A's shelve that would set Team B's material back is refused"), Outside.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
	TestEqual(TEXT("Team B's material keeps its value"), Theirs->Friction, 0.75f);
	TestEqual(TEXT("and so does Team A's: nothing was shelved"), Mine->Friction, 0.75f);
	TestFalse(TEXT("the refusal names nothing of Team B's"), Outside.Message.Contains(TEXT("PM_ShelveTheirs")));

	// Positive control: Team A's branch over its own material alone shelves, and is Team A's to discard.
	Opened(Fixture.A, Name, {Mine}, 0.25f, 0.75f);
	TestTrue(TEXT("Team A shelves its own branch"), ShelveCall(*Bridge, Fixture.A, TEXT("shelve"), Name, TEXT("pg-shelve-reach-own")).bSuccess);
	TestEqual(TEXT("setting its material back"), Mine->Friction, 0.25f);
	TestTrue(TEXT("and discards it"), ShelveCall(*Bridge, Fixture.A, TEXT("discard"), Name, TEXT("pg-shelve-reach-discard")).bSuccess);
	return true;
}
#endif
