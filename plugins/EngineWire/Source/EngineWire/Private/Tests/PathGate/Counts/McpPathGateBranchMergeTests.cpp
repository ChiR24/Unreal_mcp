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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateBranchMergeTest, "EngineWire.PathGate.BranchMerge",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateBranchMerge
{
// system_control branch with Op on the branch Name, as Caller sends it: the gate keeps the caller under the call's id and
// the dispatch makes it the running request's principal, as on /mcp and the bridge.
FMcpCapturedResponse BranchCall(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal& Caller, const TCHAR* Op, const FString& Name, const FString& Id)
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

// Caller's only log: the shelved branch Name, whose graph sets each of Objects.
void Shelved(const FMcpCapabilityPrincipal& Caller, const FString& Name, const TArray<UObject*>& Objects)
{
	McpSwarm::Logs().Remove(Caller.Identity);
	McpSwarm::FAgentLog& Log = McpSwarm::LogsOf(Caller.Identity).Last();
	Log.Branch = Name;
	Log.bShelved = true;
	Log.Shelf = MakeShared<McpSwarm::FShelf>();
	Log.Shelf->Agent = Caller.Identity;
	Log.Shelf->Name = Name;
	for (const UObject* Object : Objects)
	{
		Log.Shelf->Graph.Apply(McpSwarm::BaseAdd(TEXT("object:") + Object->GetPathName()));
	}
}
} // namespace McpPathGateBranchMerge

// Team A's shelved branch whose merge would set Team B's materials is refused, and the refusal reads the same whether one
// of Team B's objects lies in it or two, naming none: neither their names nor their number is Team A's. Team A may still
// discard its branch.
bool FMcpPathGateBranchMergeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!McpRequireIsolatedTest(*this)) return false;
	using namespace McpPathGateBranchMerge;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("subsystem"), Bridge))
	{
		return false;
	}
	FMcpPathGateFixture Fixture;
	Fixture.A.Identity += FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UPhysicalMaterial* First = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_BranchMergeFirst"));
	UPhysicalMaterial* Second = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_BranchMergeSecond"));
	const TMap<FString, TArray<McpSwarm::FAgentLog>> Before = McpSwarm::Logs();
	ON_SCOPE_EXIT { McpSwarm::Logs() = Before; };
	const FString Name = TEXT("pg-branch-merge");

	Shelved(Fixture.A, Name, {First});
	const FMcpCapturedResponse One = BranchCall(*Bridge, Fixture.A, TEXT("merge"), Name, TEXT("pg-branch-merge-one"));
	Shelved(Fixture.A, Name, {First, Second});
	const FMcpCapturedResponse Two = BranchCall(*Bridge, Fixture.A, TEXT("merge"), Name, TEXT("pg-branch-merge-two"));
	TestEqual(TEXT("Team A's merge that would set Team B's material is refused"), One.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
	TestEqual(TEXT("with two of them too"), Two.ErrorCode, One.ErrorCode);
	TestEqual(TEXT("in the same words: what lies outside is not counted"), Two.Message, One.Message);
	TestFalse(TEXT("nor listed"), (One.Result.IsValid() && One.Result->HasField(TEXT("outside"))) ||
		(Two.Result.IsValid() && Two.Result->HasField(TEXT("outside"))));
	TestFalse(TEXT("nor named"), Two.Message.Contains(TEXT("PM_BranchMerge")));

	// Positive control: the refused branch is still Team A's to discard.
	TestTrue(TEXT("Team A discards its branch"), BranchCall(*Bridge, Fixture.A, TEXT("discard"), Name, TEXT("pg-branch-merge-discard")).bSuccess);
	// A missing object fails after the disk shelf has been read. Retry from disk, not the in-memory branch.
	McpSwarm::FShelf Saved;
	Saved.Agent = Fixture.A.Identity;
	Saved.Name = Name;
	Saved.Graph = McpSceneCrdt::FReplica(Saved.Agent);
	const FString Absent = TEXT("object:") + Fixture.TeamA + TEXT("/Gone.Gone");
	Saved.Graph.Apply(McpSwarm::BaseAdd(Absent));
	Saved.Graph.Set(Absent, TEXT("Friction"), TEXT("0.5"));
	ON_SCOPE_EXIT { McpSwarm::DropShelf(Saved.Agent, Name); };
	if (!TestTrue(TEXT("shelf persisted"), McpSwarm::SaveShelf(Saved))) return false;
	McpSwarm::Logs().Remove(Saved.Agent);
	const auto Incomplete = BranchCall(*Bridge, Fixture.A, TEXT("merge"), Name, TEXT("pg-merge-unresolved"));
	TestEqual(TEXT("merge refused, not discarded"), Incomplete.ErrorCode, FString(TEXT("MERGE_INCOMPLETE")));
	McpSwarm::Logs().Remove(Saved.Agent);
	McpSwarm::FShelf Reloaded;
	TestTrue(TEXT("all operations survive failed merge"), McpSwarm::LoadShelf(Saved.Agent, Name, Reloaded) &&
		Reloaded.Graph.Log().Num() == Saved.Graph.Log().Num() && Reloaded.Graph.ValueOf(Absent, TEXT("Friction")));
	return true;
}
#endif
