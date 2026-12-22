// Copyright (c) 2025 EngineWire Contributors
//
// compile_fire_spread's writes (McpFireDirector.h), back on the game thread once the proof is in. Everything is planned
// again first (McpFireCompilePlan.cpp: the level may have changed while the proof ran), and a timeScale the call gave is
// checked against the kept Play test's hold, so a refusal still writes nothing. Then the assets (the director Blueprint,
// the fire clock and material, each saved), then the level's edits as one undo step (the director placed, reused or
// replaced; the cells' actor placed or rebuilt in its level; the director given both), taken back on a failure. A
// failure after the Blueprint was written puts its recipe back as it was, so a placed director keeps running what it
// ran, and the reply says what was written.

#include "Fire/McpFireDirector.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Materials/MaterialParameterCollection.h"
#include "McpPhysicsDirector.h"

namespace McpFire
{
namespace
{
const TCHAR* const FireRole = TEXT("fire director");
/** Game seconds the slowest bounded watch burns before the Play test's hold ends: the default timeScale's margin, and the
 *  least a timeScale the call gives must leave. */
constexpr double FireHoldMargin = 2.0;

void FireSetObject(AActor& Director, const TCHAR* Name, UObject* Value)
{
    if (const FObjectPropertyBase* Slot = CastField<FObjectPropertyBase>(Director.GetClass()->FindPropertyByName(Name)))
    {
        Slot->SetObjectPropertyValue_InContainer(&Director, Value);
    }
}

/** The Play test: each bounded watch burns inside its bounds by the hold's end, and not yet at 0.5 s if its lower bound
 *  is later than a second; a watch proven never reached is still unburnt at the end. */
TArray<FString> FireFacts(const FSpec& Spec, const FBounds& Bounds, const FString& Label, double TimeScale, double Hold)
{
    TArray<FString> Facts;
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
    return Facts;
}

/** Why a timeScale the call gave keeps a Play test that cannot pass, or empty: with keepPlayTest, the slowest bounded
 *  watch (Slowest fire minutes at the latest) must burn FireHoldMargin game seconds before the hold ends, as the default
 *  timeScale is chosen to do; a slower clock checks the watches before the fire can have reached them. */
FString FireClockTooSlow(const TSharedPtr<FJsonObject>& Payload, double Slowest, double TimeScale, double Hold)
{
    const double Late = Slowest / TimeScale, Room = Hold - FireHoldMargin;
    if (!Payload->HasField(TEXT("timeScale")) || !GetJsonBoolField(Payload, TEXT("keepPlayTest"), false) || Late <= Room * (1.0 + 1e-4))
    {
        return FString();
    }
    const double Longer = FMath::CeilToDouble((Late + FireHoldMargin) * 10.0) / 10.0;
    const FString OrHold = Longer <= 60.0 ? FString::Printf(TEXT(", playTestHoldSeconds at least %.1f"), Longer) : FString(TEXT(" (no playTestHoldSeconds up to 60 leaves room)"));
    return FString::Printf(TEXT("At timeScale %g the slowest watched cell may burn as late as %.1f game seconds into Play (%.3f fire minutes), but the kept Play test checks "
                                "every watched cell at %g s, and needs each burnt %g s before that. Give timeScale at least %.6g%s, or leave timeScale out (its default fits "
                                "the hold). Nothing was written."),
                           TimeScale, Late, Slowest, Hold, FireHoldMargin, Slowest / Room, *OrHold);
}
} // namespace

void FinishCompile(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload, const FString& Level,
                   const FSpec& Spec, const FProved& Proved)
{
    const FBounds& Bounds = Proved.Bounds;
    const TSharedPtr<FJsonObject> Out = Report(Spec, Bounds);
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    FString Why, Code;
    if (McpHandlerUtils::IsPlaySessionRunning() || !World || World->GetOutermost()->GetName() != Level)
    {
        // Play started while the proof ran: the code the gateway refuses this compile with during Play
        const bool bPlay = McpHandlerUtils::IsPlaySessionRunning();
        Bridge.SendAutomationResponse(Socket, RequestId, false,
                                      bPlay ? TEXT("Play started while the fire was being proven; nothing was written. Call again once Play has ended.")
                                            : TEXT("The level open in the editor changed while the fire was being proven; nothing was written. Compile again in the level it should burn."),
                                      Out, bPlay ? TEXT("EDITOR_STATE_MISMATCH") : TEXT("LEVEL_CHANGED"));
        return;
    }
    if (Bounds.Outside > 0)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, TEXT("A sampled weather burnt a cell outside the proven bounds; nothing was written."), Out, TEXT("PROOF_FAULT"));
        return;
    }
    // planned again: an actor or an asset may have come or gone while the proof ran
    FCompilePlan Plan;
    if (!PlanCompile(*World, Payload, Plan, Why, Code))
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, TEXT("Nothing was written: checked again once the fire was proven, the compile is refused. ") + Why, Out, Code);
        return;
    }
    // the game's clock: by default the slowest bounded watch burns FireHoldMargin seconds before the Play test's hold ends
    const double Hold = FMath::Clamp(GetJsonNumberField(Payload, TEXT("playTestHoldSeconds"), 12.0), 4.0, 60.0);
    double Slowest = 0.0;
    for (const int32 C : Spec.Watch)
    {
        Slowest = Bounds.Hi[C] < Never ? FMath::Max(Slowest, Bounds.Hi[C]) : Slowest;
    }
    const double TimeScale = GetJsonNumberField(Payload, TEXT("timeScale"), Slowest > 0.0 ? Slowest / (Hold - FireHoldMargin) : 1.0);
    const FString TooSlow = FireClockTooSlow(Payload, Slowest, TimeScale, Hold);
    if (!TooSlow.IsEmpty())
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, TooSlow, Out, TEXT("TIME_SCALE_TOO_SLOW"));
        return;
    }
    const double PreviewMinutes = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("previewMinutes"), 0.5 * Slowest));
    UBlueprint* Blueprint = McpPhysicsDirector::ActorBlueprint(Plan.Director.Path, true, FireRole, Why, Code);
    if (!Blueprint)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, Why + TEXT(" Nothing was written."), Out, Code);
        return;
    }
    McpPhysicsDirector::FRecipeBefore Before(Blueprint);
    const McpBlueprintBehaviour::FAuthorResult Written =
        McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Blueprint->GetPathName(), DirectorRecipe(Spec.Grid, Spec.Box, TimeScale, Spec.Watch), Before.Snapshot());
    const FString Path = Blueprint->GetPathName(); // read first: putting it back may read the Blueprint back from disk
    if (!Written.bApplied)
    {
        // Author takes its own failure back in the open Blueprint, but a replaced recipe is only on disk: put back either way
        Bridge.SendAutomationResponse(Socket, RequestId, false, Written.Message + Before.PutBack(), Written.Report, Written.ErrorCode);
        return;
    }
    Out->SetStringField(TEXT("blueprintPath"), Path);
    // a step that fails from here on leaves the level as it was and puts the Blueprint's recipe back as it was before
    const auto Refuse = [&](const FString& What, const FString& WhatCode) {
        const FString Back = Before.PutBack();
        Bridge.SendAutomationResponse(Socket, RequestId, false,
                                      What + TEXT(" The level was left as it was.") +
                                          (Back.IsEmpty() ? FString::Printf(TEXT(" The fire director Blueprint %s keeps this compile's recipe."), *Path) : Back),
                                      Out, WhatCode);
    };
    if (!McpPhysicsDirector::AuthoredAndSaved(Written, *Blueprint, Why, Code))
    {
        Refuse(Why, Code);
        return;
    }
    FLookAssets Assets;
    if (!MakeLookAssets(Bridge, RequestId, Plan.Look, PreviewMinutes / TimeScale, Assets, Why, Code))
    {
        Refuse(FString::Printf(TEXT("The fire director Blueprint %s was written, but the fire's look was not: %s."), *Path, *Why), Code);
        return;
    }
    FLook Look;
    AActor* Director = nullptr;
    {
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Fire Spread")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        const FVector Middle = Spec.Grid.Origin + FVector(0.5 * (Spec.Grid.Nx - 1) * Spec.Grid.CellCm, 0.5 * (Spec.Grid.Ny - 1) * Spec.Grid.CellCm, 0.0);
        // the placed director found again by name, or one placed in its stead (the one it replaces taken away)
        Director = McpPhysicsDirector::PlaceDirector(*World, Plan.Director, Blueprint->GeneratedClass, FTransform(Middle));
        ULevel* Home = Director ? Director->GetLevel() : nullptr;
        Why = Home ? FString() : FString(TEXT("the director could not be placed in the level")), Code = Home ? FString() : FString(TEXT("SPAWN_FAILED"));
        if (!Home || !PlaceCells(*World, *Home, Spec.Grid, Plan.Cells, Proved.Preview, TimeScale, Assets, Look, Why, Code))
        {
            Transaction.TakeBack();
            Refuse(FString::Printf(TEXT("The fire director Blueprint %s and the fire's clock and material in %s were written, but %s."), *Path, *Plan.Look.Folder, *Why),
                   Code);
            return;
        }
        Director->Modify();
        Director->Tags.AddUnique(FName(Tag));
        FireSetObject(*Director, Vars::Cells, Look.Cells);
        FireSetObject(*Director, Vars::Clock, Assets.Clock);
        McpPhysicsDirector::StampLevelBuild(*Director, Vars::Build);
        Director->MarkPackageDirty();
        Transaction.DescribeInto(Out);
    }
    Out->SetStringField(TEXT("director"), Director->GetActorLabel());
    Out->SetStringField(TEXT("cellsActor"), Look.Actor->GetActorLabel());
    Out->SetStringField(TEXT("material"), Assets.Material->GetPathName());
    Out->SetStringField(TEXT("clockCollection"), Assets.Clock->GetPathName());
    Out->SetNumberField(TEXT("timeScale"), McpFindings::Round(TimeScale, 1e-6));
    Out->SetNumberField(TEXT("previewMinutes"), McpFindings::Round(PreviewMinutes, 1e-3));
    int32 Lit = 0;
    for (const double T : Proved.Preview)
    {
        Lit += T <= PreviewMinutes ? 1 : 0;
    }
    Out->SetNumberField(TEXT("previewBurntCells"), Lit);
    McpPlayTests::KeepCompiledInto(*Out, Payload, TEXT("animation_physics.compile_fire_spread"), FireFacts(Spec, Bounds, Director->GetActorLabel(), TimeScale, Hold), Hold);
    Bridge.SendAutomationResponse(Socket, RequestId, true,
                                  FString::Printf(TEXT("Fire compiled: %d cells in %s, proof %s over %d weather boxes. Press Play to burn it."), Spec.Grid.Num(), *Director->GetActorLabel(),
                                                  *GetJsonStringField(Out, TEXT("verdict")), Bounds.Boxes),
                                  Out);
}
} // namespace McpFire
