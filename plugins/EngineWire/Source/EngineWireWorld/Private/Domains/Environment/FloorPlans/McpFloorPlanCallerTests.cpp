// Copyright (c) 2025 EngineWire Contributors

#include "Testing/McpIsolatedTest.h"
#include "Domains/Environment/FloorPlans/McpFloorPlan.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFloorPlanCallerTest, "EngineWire.Environment.FloorPlan.Caller",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
const FName FloorPlanTestTag(TEXT("mcp.floorplan:McpFloorPlanCaller"));

// Level given to World as the engine's streaming gives one: World owns it, and holds it where its actor iterators read.
void FloorPlanTestGive(ULevel& Level, UWorld& World)
{
    Level.OwningWorld->FindOrAddCollectionByType(ELevelCollectionType::DynamicSourceLevels).RemoveLevel(&Level);
    Level.OwningWorld = &World;
    World.FindOrAddCollectionByType(ELevelCollectionType::DynamicSourceLevels).AddLevel(&Level);
}

AStaticMeshActor* FloorPlanTestOldPiece(UWorld& World)
{
    AStaticMeshActor* Piece = World.SpawnActor<AStaticMeshActor>(FVector(0.0, 0.0, -90000.0), FRotator::ZeroRotator);
    if (Piece) Piece->Tags.Add(FloorPlanTestTag);
    return Piece;
}
} // namespace

// Known answers, for a caller held to the folder of the open level with another team's sublevel in it: while that sublevel
// is the editor's current level the call is refused before any work; built in its own level, the shell takes down its own
// old piece of the name and leaves the other team's, tagged alike. The shell went into whatever level was current, and
// every loaded piece of its name was deleted.
bool FMcpFloorPlanCallerTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    using namespace McpFloorPlan;
    UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    UWorld* Open = McpHandlerUtils::GetEditorWorld();
    if (!Bridge || !Open || McpHandlerUtils::IsPlaySessionRunning())
    {
        AddError(TEXT("No editor subsystem or editor level, or Play runs; the floor plan's caller cannot be proven here."));
        return false;
    }
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Game/McpFloorPlanCaller_%s/L_Theirs"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UWorld* Theirs = UWorld::CreateWorld(EWorldType::Editor, false, FName(TEXT("L_Theirs")), Package, true);
    if (!TestNotNull(TEXT("the other team's level"), Theirs)) return false;
    FMcpCapabilityPrincipal Caller;
    Caller.Identity = TEXT("scoped:floor-plan");
    Caller.Scopes = {EMcpCapabilityScope::Read, EMcpCapabilityScope::Write, EMcpCapabilityScope::Destructive};
    Caller.AllowedPathPrefixes = {FPackageName::GetLongPackagePath(Open->GetOutermost()->GetName())};
    const bool bWasDirty = Open->GetOutermost()->IsDirty();
    ULevel* Current = Open->GetCurrentLevel();
    AStaticMeshActor* Old = FloorPlanTestOldPiece(*Open);
    AStaticMeshActor* Foreign = FloorPlanTestOldPiece(*Theirs);
    FloorPlanTestGive(*Theirs->PersistentLevel, *Open);
    Open->AddLevel(Theirs->PersistentLevel);

    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("name"), TEXT("McpFloorPlanCaller"));
    Payload->SetBoolField(TEXT("navigation"), false);
    {
        const McpCapabilityPrincipal::FActiveRequestScope Scope(&Caller);
        Open->SetCurrentLevel(Theirs->PersistentLevel);
        const FMcpCapturedResponse Refused = McpCaptureResponse(TEXT("floor-plan-theirs"), [&]() { HandleCompileFloorPlan(*Bridge, TEXT("floor-plan-theirs"), Payload, nullptr); }, false);
        TestEqual(TEXT("a shell for another team's level is refused at once"), Refused.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
        Open->SetCurrentLevel(Current);

        // One box of one room, as the worker leaves the job.
        FPlanJob Job;
        Job.World = Open;
        Job.Level = Current;
        Job.Payload = Job.Stated = Payload;
        Job.Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
        Job.Plan.Heights = {300.0};
        Job.Plan.Rooms.Add({TEXT("Hall"), 0, FRect{FVector2D(0, 0), FVector2D(400, 400)}});
        Job.Reach.Reached = {true};
        FPiece Floor;
        Floor.Center = FVector(0.0, 0.0, -80000.0);
        Floor.Size = FVector(400.0, 400.0, 20.0);
        const auto Empty = McpCaptureResponse(TEXT("floor-plan-empty"), [&]() { CommitPlan(*Bridge, TEXT("floor-plan-empty"), nullptr, Job); }, false);
        TestEqual(TEXT("no pieces cannot replace a shell"), Empty.ErrorCode, FString(TEXT("SPAWN_FAILED")));
        TestTrue(TEXT("both shells remain untouched"), IsValid(Old) && IsValid(Foreign));
        Job.Pieces = {Floor};
        const FMcpCapturedResponse Built = McpCaptureResponse(TEXT("floor-plan-own"), [&]() { CommitPlan(*Bridge, TEXT("floor-plan-own"), nullptr, Job); }, false);
        TestTrue(FString::Printf(TEXT("in its own level it is built (%s)"), *Built.Message), Built.bCaptured && Built.bSuccess);
    }
    TestFalse(TEXT("its own old piece of that name is replaced"), IsValid(Old));
    TestTrue(TEXT("the other team's stays"), IsValid(Foreign));

    Open->RemoveLevel(Theirs->PersistentLevel);
    FloorPlanTestGive(*Theirs->PersistentLevel, *Theirs);
    TArray<AActor*> Mine;
    for (TActorIterator<AActor> It(Open); It; ++It)
    {
        if (It->Tags.Contains(FloorPlanTestTag)) Mine.Add(*It);
    }
    TestEqual(TEXT("one piece stands in its own level"), Mine.Num(), 1);
    for (AActor* Actor : Mine) Open->EditorDestroyActor(Actor, false);
    GEditor->ResetTransaction(FText::FromString(TEXT("floor plan caller test")));
    Open->GetOutermost()->SetDirtyFlag(bWasDirty);
    Package->SetDirtyFlag(false);
    Theirs->DestroyWorld(false);
    return true;
}
#endif
