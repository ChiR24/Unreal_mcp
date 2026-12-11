// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics audit_fire_spread and compile_fire_spread (McpFire.h). The audit reads the call (McpFireSpec.cpp),
// proves the arrival bounds over the weather box (McpFireBounds.cpp) and reports them, writing nothing. The compile does
// the same, then writes the director Blueprint (McpFireRecipe.cpp), places it, lays the cells and their look
// (McpFireLook.cpp: the editor shows the fire at previewMinutes under the box's centre weather) and keeps a Play test:
// every watched cell burns inside its proven bounds, and those proven not to burn early have not burnt half a second in.

#include "Fire/McpFireDirector.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialParameterCollection.h"
#include "McpPhysicsDirector.h"
#include "Misc/PackageName.h"

namespace McpFire
{
namespace
{
constexpr const TCHAR* DefaultPath = TEXT("/Game/Fire/BP_FireDirector");

UWorld* FireWorld(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World || McpHandlerUtils::IsPlaySessionRunning())
    {
        Bridge.SendAutomationError(Socket, RequestId, World ? TEXT("Stop Play first: the fire is laid on the editor level.") : TEXT("No editor world."), World ? TEXT("PIE_ACTIVE") : TEXT("EDITOR_NOT_READY"));
        return nullptr;
    }
    return World;
}

/** The call read and proven; null with the refusal sent. */
TSharedPtr<FJsonObject> ReadAndProve(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, UWorld& World, const TSharedPtr<FJsonObject>& Payload,
                                     FSpec& Spec, FBounds& Bounds)
{
    // the fire's own actors (its cells) never stand as ground
    TArray<const AActor*> Ignore;
    for (TActorIterator<AActor> It(&World); It; ++It)
    {
        if (It->Tags.Contains(FName(Tag)))
        {
            Ignore.Add(*It);
        }
    }
    FString Why, Code;
    if (!ReadSpec(World, Payload, Ignore, Spec, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return nullptr;
    }
    Bounds = Prove(Spec.Grid, Spec.Box, Spec.Watch, Spec.MaxBoxes, Spec.Tolerance, Spec.MaxSamples);
    return Report(Spec, Bounds);
}

void SetObject(AActor& Director, const TCHAR* Name, UObject* Value)
{
    if (const FObjectPropertyBase* Slot = CastField<FObjectPropertyBase>(Director.GetClass()->FindPropertyByName(Name)))
    {
        Slot->SetObjectPropertyValue_InContainer(&Director, Value);
    }
}
} // namespace

bool HandleAuditFire(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = FireWorld(Bridge, RequestId, Socket);
    FSpec Spec;
    FBounds Bounds;
    const TSharedPtr<FJsonObject> Out = World ? ReadAndProve(Bridge, RequestId, Socket, *World, Payload, Spec, Bounds) : nullptr;
    if (!Out)
    {
        return true;
    }
    McpHandlerUtils::MarkNoAssetsChanged(Out);
    Bridge.SendAutomationResponse(Socket, RequestId, true,
                                  FString::Printf(TEXT("Fire spread %s over %d cells and %d weather boxes (nothing written)."), *GetJsonStringField(Out, TEXT("verdict")), Spec.Grid.Num(), Bounds.Boxes), Out);
    return true;
}

bool HandleCompileFire(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = FireWorld(Bridge, RequestId, Socket);
    FSpec Spec;
    FBounds Bounds;
    const TSharedPtr<FJsonObject> Report = World ? ReadAndProve(Bridge, RequestId, Socket, *World, Payload, Spec, Bounds) : nullptr;
    if (!Report)
    {
        return true;
    }
    if (Bounds.Outside > 0)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, TEXT("A sampled weather burnt a cell outside the proven bounds; nothing was written."), Report, TEXT("PROOF_FAULT"));
        return true;
    }
    // the game's clock: the slowest bounded watch burns two seconds before the Play test's hold ends
    const double Hold = FMath::Clamp(GetJsonNumberField(Payload, TEXT("playTestHoldSeconds"), 12.0), 4.0, 60.0);
    double Slowest = 0.0;
    for (const int32 C : Spec.Watch)
    {
        Slowest = Bounds.Hi[C] < Never ? FMath::Max(Slowest, Bounds.Hi[C]) : Slowest;
    }
    const double TimeScale = GetJsonNumberField(Payload, TEXT("timeScale"), Slowest > 0.0 ? Slowest / (Hold - 2.0) : 1.0);
    if (!(TimeScale > 0.0) || !FMath::IsFinite(TimeScale))
    {
        // the game divides by it: the editor's preview, the director's clock and the Play test's early check
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("timeScale must be above 0 (fire minutes per game second), not %g; nothing was written."), TimeScale), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    // the preview: arrivals under the box's centre weather, shown at previewMinutes
    double Centre[AxisCount];
    for (int32 A = 0; A < AxisCount; ++A)
    {
        Centre[A] = 0.5 * (Spec.Box.Lo[A] + Spec.Box.Hi[A]);
    }
    TArray<double> Rate, Preview;
    PointRates(Spec.Grid, PointWeather(Centre), Rate);
    Arrivals(Spec.Grid, Rate, ERound::Nearest, Preview);
    const double PreviewMinutes = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("previewMinutes"), 0.5 * Slowest));
    FString Why, Code;
    UBlueprint* Blueprint = McpPhysicsDirector::ActorBlueprint(GetJsonStringField(Payload, TEXT("blueprintPath"), DefaultPath), true, TEXT("fire director"), Why, Code);
    if (!Blueprint)
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    McpBlueprintBehaviour::FAuthorResult Written = McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Blueprint->GetPathName(), DirectorRecipe(Spec.Grid, Spec.Box, TimeScale, Spec.Watch));
    if (!Written.bApplied)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, Written.Message, Written.Report, Written.ErrorCode);
        return true;
    }
    const FString Name = GetJsonStringField(Payload, TEXT("actorName"), TEXT("FireDirector"));
    AActor* Director = McpPhysicsDirector::Placed(*World, Blueprint->GeneratedClass, Name);
    const FVector Middle = Spec.Grid.Origin + FVector(0.5 * (Spec.Grid.Nx - 1) * Spec.Grid.CellCm, 0.5 * (Spec.Grid.Ny - 1) * Spec.Grid.CellCm, 0.0);
    Director = Director ? Director : SpawnActorInEditorWorld<AActor>(Blueprint->GeneratedClass, Middle, FRotator::ZeroRotator, Name);
    if (!Director)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, TEXT("The fire director Blueprint was written, but it could not be placed in the level."), Report, TEXT("SPAWN_FAILED"));
        return true;
    }
    Director->Modify();
    Director->Tags.AddUnique(FName(Tag));
    const FString Folder = GetJsonStringField(Payload, TEXT("fireFolder"), TEXT("/Game/Fire/") + FPackageName::GetShortName(World->GetOutermost()->GetName()));
    FLook Look;
    if (!ApplyLook(Bridge, RequestId, *World, Spec.Grid, Folder, Director->GetActorLabel() + TEXT("_Cells"), Preview, TimeScale, PreviewMinutes / TimeScale, Look, Why, Code))
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("The fire director was written and placed, but its look was not: %s"), *Why), Report, Code);
        return true;
    }
    SetObject(*Director, Vars::Cells, Look.Cells);
    SetObject(*Director, Vars::Clock, Look.Clock);
    Director->MarkPackageDirty();
    Report->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
    Report->SetStringField(TEXT("director"), Director->GetActorLabel());
    Report->SetStringField(TEXT("cellsActor"), Look.Actor->GetActorLabel());
    Report->SetStringField(TEXT("material"), Look.Material);
    Report->SetStringField(TEXT("clockCollection"), Look.Clock->GetPathName());
    Report->SetNumberField(TEXT("timeScale"), McpFindings::Round(TimeScale, 1e-6));
    Report->SetNumberField(TEXT("previewMinutes"), McpFindings::Round(PreviewMinutes, 1e-3));
    int32 Lit = 0;
    for (const double T : Preview)
    {
        Lit += T <= PreviewMinutes ? 1 : 0;
    }
    Report->SetNumberField(TEXT("previewBurntCells"), Lit);
    // the Play test: each bounded watch burns inside its bounds by the hold's end, and not yet at 0.5 s if its lower
    // bound is later than a second; a watch proven never reached is still unburnt at the end
    TArray<FString> Facts;
    const FString Label = Director->GetActorLabel();
    for (int32 W = 0; W < Spec.Watch.Num(); ++W)
    {
        const int32 C = Spec.Watch[W];
        const FString Var = FString::Printf(TEXT("%s.%s%d"), *McpPlayTests::AssertionName(Label), Vars::WatchPrefix, W);
        if (Bounds.Hi[C] >= Never)
        {
            // no weather in the box brings the fire there (a firebreak holds): it must still be unburnt at the end
            if (Bounds.Lo[C] >= Never)
            {
                Facts.Add(FString::Printf(TEXT("at %g: %s < 0"), Hold, *Var));
            }
            continue;
        }
        Facts.Add(FString::Printf(TEXT("at %g: (%s >= %.6f and %s <= %.6f)"), Hold, *Var, FMath::FloorToDouble(Bounds.Lo[C] * 1e6) / 1e6, *Var, FMath::CeilToDouble(Bounds.Hi[C] * 1e6) / 1e6));
        if (Bounds.Lo[C] / TimeScale > 1.0)
        {
            Facts.Add(FString::Printf(TEXT("at 0.5: %s < 0"), *Var));
        }
    }
    McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("animation_physics.compile_fire_spread"), Facts, Hold);
    Bridge.SendAutomationResponse(Socket, RequestId, true,
                                  FString::Printf(TEXT("Fire compiled: %d cells in %s, proof %s over %d weather boxes. Press Play to burn it."), Spec.Grid.Num(), *Label,
                                                  *GetJsonStringField(Report, TEXT("verdict")), Bounds.Boxes),
                                  Report);
    return true;
}
} // namespace McpFire
