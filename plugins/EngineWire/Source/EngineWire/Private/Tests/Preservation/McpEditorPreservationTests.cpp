// McpEditorPreservationTests.cpp — the editor's own state outlives a call that must not spend it: work changed after a
// restart was agreed, the shared state EngineWire's tests would change, a script trial that ran no assertion, and the
// sequence bindings a removal did not name.

#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domains/ControlEditor/Session/McpDelayedExit.h"
#include "Domains/Scripts/McpScript.h"
#include "Domains/Sequence/McpSeqEditorSupport.h"
#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveDelayedExit, "EngineWire.Preservation.DelayedExit", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveDelayedExit::RunTest(const FString&)
{
    McpDelayedExit::FApproval Scope;
    UPackage* Package = McpCreatePackageOrNull(TEXT("/Temp/McpExit_") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
    if (!TestNotNull(TEXT("temporary package"), Package)) return false;
    Scope.Packages.Add(Package);
    TestFalse(TEXT("a new package cancels exit"), Scope.Current({Package, GetTransientPackage()}));
    const FDelegateHandle Watch = Scope.Watch();
    Package->SetDirtyFlag(true);
    Package->MarkPackageDirty();
    UPackage::PackageMarkedDirtyEvent.Remove(Watch);
    TestTrue(TEXT("subsequent marks invalidate prior approval"), *Scope.Edited);
    *Scope.Edited = false;
    ++Scope.Revision;
    TestFalse(TEXT("a new edit of the same package cancels exit"), Scope.Current({Package}));
    Package->SetDirtyFlag(false);
    Package->MarkAsGarbage();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveTestHost, "EngineWire.Preservation.TestHost", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveTestHost::RunTest(const FString&)
{
    using namespace McpSystemControlHandlers;
    TestTrue(TEXT("no editor-state fixture by default"), McpRequiresIsolatedHost(TEXT("EngineWire.AssetWorkflow.GenerateLods"), false));
    TestFalse(TEXT("isolated host can opt in"), McpRequiresIsolatedHost(TEXT("EngineWire.AssetWorkflow.GenerateLods"), true));
    TestFalse(TEXT("project tests unaffected"), McpRequiresIsolatedHost(TEXT("Project.Math"), false));
    TestFalse(TEXT("nor the play tests a project keeps"), McpRequiresIsolatedHost(TEXT("EngineWire.Generated.door_opens"), false));
    // Without a filter a normal editor runs what else there is; only a filter that means EngineWire's own finds nothing to run.
    TArray<FAutomationTestInfo> Available, All, Ours, Isolated;
    FAutomationTestFramework::Get().GetValidTestNames(Available);
    int32 AllMatched = 0, OursMatched = 0, IsolatedMatched = 0;
    const int32 Own = McpPickTests(Available, FString(), 1, false, All, AllMatched);
    TestTrue(TEXT("this very test is left out"), Own > 0 && AllMatched == Available.Num() - Own && All.Num() == FMath::Min(1, AllMatched));
    TestTrue(TEXT("nothing left to run"), McpPickTests(Available, TEXT("EngineWire.Preservation"), 50, false, Ours, OursMatched) > 0 && OursMatched == 0);
    TestTrue(TEXT("a disposable editor runs them"), McpPickTests(Available, TEXT("EngineWire.Preservation"), 50, true, Isolated, IsolatedMatched) == 0 && Isolated.Num() == FMath::Min(50, IsolatedMatched));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveTrialEvidence, "EngineWire.Preservation.TrialEvidence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveTrialEvidence::RunTest(const FString&)
{
    using namespace McpScript;
    auto* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!TestNotNull(TEXT("subsystem"), Bridge)) return false;
    FRunLimits Limits;
    Limits.DeadlineSeconds = FPlatformTime::Seconds() + 5;
    const TSet<FString> None;
    FMcpCapabilityPrincipal Principal;
    for (const bool bRun : {false, true}) {
        TArray<McpGraphCode::FSExpr> Forms;
        FString Why;
        FRunner Runner(*Bridge, TEXT("preserve-trial"), nullptr, Principal, None, Limits);
        if (!TestTrue(TEXT("parse"), McpGraphCode::ParseSExpr(bRun ? TEXT("(if true (expect true))") : TEXT("(if false (expect true))"), Forms, Why))) return false;
        TestTrue(TEXT("script runs"), Runner.Run(Forms));
        TestEqual(TEXT("only executed assertions count"), Runner.AssertionsRun, bRun ? 1 : 0);
    }
    FTrialOutcome Trial;
    Trial.bRan = Trial.bPassed = true;
    TestFalse(TEXT("restoration failure stops the trials"), Trial.CanAdvance());
    Trial.bRestored = true;
    TestTrue(TEXT("clean run may advance"), Trial.CanAdvance());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveSequenceBindings, "EngineWire.Preservation.SequenceBindings", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveSequenceBindings::RunTest(const FString&)
{
    ULevelSequence* Sequence = NewObject<ULevelSequence>();
    Sequence->Initialize();
    UMovieScene* Scene = Sequence->GetMovieScene();
    const FGuid A = Scene->AddPossessable(TEXT("Same"), AActor::StaticClass());
    const FGuid B = Scene->AddSpawnable(TEXT("Same"), *NewObject<AActor>(Scene));
    TestFalse(TEXT("ambiguous name does not pick a binding"), McpSequenceKeyframes::ResolveBindingGuid(Scene, FString(), TEXT("Same")).IsValid());
    TestTrue(TEXT("both remain"), Scene->FindBinding(A) && Scene->FindBinding(B));
    TestEqual(TEXT("spawnable removed"), RemovePossessableTree(Sequence, Scene, B), 0);
    TestTrue(TEXT("only targeted binding removed"), !Scene->FindBinding(B) && Scene->FindBinding(A));
    TestEqual(TEXT("cannot claim the same binding twice"), RemovePossessableTree(Sequence, Scene, B), INDEX_NONE);
    const FGuid Child = Scene->AddPossessable(TEXT("Child"), AActor::StaticClass());
#if MCP_HAS_POSSESSABLE_PARENT_OWNER
    Scene->FindPossessable(Child)->SetParent(A, Scene);
#else
    Scene->FindPossessable(Child)->SetParent(A);
#endif
    TestFalse(TEXT("overlapping selection refused"), DisjointSequenceTargets(*Scene, {Child, A}));
    TestTrue(TEXT("preflight kept parent and child"), Scene->FindBinding(A) && Scene->FindBinding(Child));
    TestEqual(TEXT("removing only the root includes its child"), RemovePossessableTree(Sequence, Scene, A), 1);
    return true;
}
#endif
