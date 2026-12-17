// Copyright (c) 2025 EngineWire Contributors
//
// compile_fire_spread's writes (McpFireDirector.h). Before the proof, on the game thread: the director's label, its own
// Blueprint (one per level and director unless the call names one) and the look's folder, every check that can
// refuse made: the caller's paths, room for the Blueprint, and the claim (a class that already serves an actor other
// than this director is never rewritten, since every instance reads the grid from its defaults). After the proof,
// back on the game thread: the same checks again, then the assets (the director Blueprint, the fire clock and
// material, each saved), then the level's edits as one undo step (the director placed, the cells' actor placed or
// rebuilt, the director given both), taken back on a failure, and the reply says what was written.

#include "Fire/McpFireDirector.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialParameterCollection.h"
#include "McpPhysicsDirector.h"
#include "Misc/PackageName.h"

namespace McpFire
{
namespace
{
const TCHAR* const FireRole = TEXT("fire director");

/** Room for Plan's director Blueprint, and, when one is there, its class serving no actor but Plan's director. */
bool FireBlueprintFree(UWorld& World, const FCompilePlan& Plan, FString& Why, FString& Code)
{
    if (!McpPhysicsDirector::CanHoldActorBlueprint(Plan.BlueprintPath, FireRole, Why, Code))
    {
        return false;
    }
    FString NoWhy, NoCode;
    const UBlueprint* Found = McpPhysicsDirector::ActorBlueprint(Plan.BlueprintPath, false, FireRole, NoWhy, NoCode);
    const FString& Name = Plan.Name;
    return !Found || McpPhysicsDirector::Claim(*Found, World, [&Name](const AActor& Each) { return Each.GetActorLabel() == Name || Each.GetName() == Name; }, FireRole, Why, Code);
}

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
} // namespace

bool PlanCompile(UWorld& World, const TSharedPtr<FJsonObject>& Payload, FCompilePlan& Out, FString& Why, FString& Code)
{
    Out.Level = World.GetOutermost()->GetName();
    Out.Name = GetJsonStringField(Payload, TEXT("actorName"));
    Out.Name = Out.Name.IsEmpty() ? FString(TEXT("FireDirector")) : Out.Name;
    Out.BlueprintPath = GetJsonStringField(Payload, TEXT("blueprintPath"));
    Out.BlueprintPath = Out.BlueprintPath.IsEmpty() ? McpPhysicsDirector::OwnBlueprintPath(World, TEXT("/Game/Fire"), Out.Name) : Out.BlueprintPath;
    Out.Folder = GetJsonStringField(Payload, TEXT("fireFolder"), TEXT("/Game/Fire/") + FPackageName::GetShortName(Out.Level));
    const double TimeScale = GetJsonNumberField(Payload, TEXT("timeScale"), 1.0);
    if (!(TimeScale > 0.0) || !FMath::IsFinite(TimeScale))
    {
        // the game divides by it: the editor's preview, the director's clock and the Play test's early check
        Why = FString::Printf(TEXT("timeScale must be above 0 (fire minutes per game second), not %g; nothing was written."), TimeScale), Code = TEXT("INVALID_ARGUMENT");
        return false;
    }
    const FString Cells = Out.Name + TEXT("_Cells");
    for (const FString& Package : {FPackageName::ObjectPathToPackageName(Out.BlueprintPath), Out.Folder / ClockAssetName(Cells), Out.Folder / MaterialAssetName(Cells)})
    {
        if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Package))
        {
            Why = FString::Printf(TEXT("%s lies outside the paths this caller may write; nothing was written."), *Package), Code = TEXT("PATH_NOT_PERMITTED");
            return false;
        }
    }
    return FireBlueprintFree(World, Out, Why, Code);
}

void FinishCompile(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload, const FCompilePlan& Plan,
                   const FSpec& Spec, const FProved& Proved)
{
    const FBounds& Bounds = Proved.Bounds;
    const TSharedPtr<FJsonObject> Out = Report(Spec, Bounds);
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    FString Why, Code;
    if (McpHandlerUtils::IsPlaySessionRunning() || !World || World->GetOutermost()->GetName() != Plan.Level)
    {
        const bool bPlay = McpHandlerUtils::IsPlaySessionRunning();
        Bridge.SendAutomationResponse(Socket, RequestId, false,
                                      bPlay ? TEXT("Play started while the fire was being proven; nothing was written. Stop Play and compile again.")
                                            : TEXT("The level open in the editor changed while the fire was being proven; nothing was written. Compile again in the level it should burn."),
                                      Out, bPlay ? TEXT("PIE_ACTIVE") : TEXT("LEVEL_CHANGED"));
        return;
    }
    if (Bounds.Outside > 0)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, TEXT("A sampled weather burnt a cell outside the proven bounds; nothing was written."), Out, TEXT("PROOF_FAULT"));
        return;
    }
    // the game's clock: the slowest bounded watch burns two seconds before the Play test's hold ends
    const double Hold = FMath::Clamp(GetJsonNumberField(Payload, TEXT("playTestHoldSeconds"), 12.0), 4.0, 60.0);
    double Slowest = 0.0;
    for (const int32 C : Spec.Watch)
    {
        Slowest = Bounds.Hi[C] < Never ? FMath::Max(Slowest, Bounds.Hi[C]) : Slowest;
    }
    const double TimeScale = GetJsonNumberField(Payload, TEXT("timeScale"), Slowest > 0.0 ? Slowest / (Hold - 2.0) : 1.0);
    const double PreviewMinutes = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("previewMinutes"), 0.5 * Slowest));
    UBlueprint* Blueprint = FireBlueprintFree(*World, Plan, Why, Code) ? McpPhysicsDirector::ActorBlueprint(Plan.BlueprintPath, true, FireRole, Why, Code) : nullptr;
    if (!Blueprint)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, Why + TEXT(" Nothing was written."), Out, Code);
        return;
    }
    const McpBlueprintBehaviour::FAuthorResult Written = McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Blueprint->GetPathName(), DirectorRecipe(Spec.Grid, Spec.Box, TimeScale, Spec.Watch));
    if (!Written.bApplied)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, Written.Message, Written.Report, Written.ErrorCode);
        return;
    }
    Out->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
    if (!GetJsonBoolField(Written.Report, TEXT("saved")))
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false,
                                      FString::Printf(TEXT("The fire director Blueprint %s was written but could not be saved (it stays changed in the editor, unsaved); the level was left as it was."),
                                                      *Blueprint->GetPathName()),
                                      Out, TEXT("SAVE_FAILED"));
        return;
    }
    const FString Label = Plan.Name + TEXT("_Cells");
    FLookAssets Assets;
    if (!MakeLookAssets(Bridge, RequestId, Plan.Folder, Label, PreviewMinutes / TimeScale, Assets, Why, Code))
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false,
                                      FString::Printf(TEXT("The fire director Blueprint %s was written, but the fire's look was not: %s. The level was left as it was."), *Blueprint->GetPathName(), *Why),
                                      Out, Code);
        return;
    }
    FLook Look;
    AActor* Director = nullptr;
    {
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Fire Spread")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        const FVector Middle = Spec.Grid.Origin + FVector(0.5 * (Spec.Grid.Nx - 1) * Spec.Grid.CellCm, 0.5 * (Spec.Grid.Ny - 1) * Spec.Grid.CellCm, 0.0);
        Director = McpPhysicsDirector::Placed(*World, Blueprint->GeneratedClass, Plan.Name);
        Director = Director ? Director : SpawnActorInEditorWorld<AActor>(Blueprint->GeneratedClass, Middle, FRotator::ZeroRotator, Plan.Name);
        Why = Director ? FString() : FString(TEXT("the director could not be placed in the level")), Code = Director ? FString() : FString(TEXT("SPAWN_FAILED"));
        if (!Director || !PlaceCells(*World, Spec.Grid, Label, Proved.Preview, TimeScale, Assets, Look, Why, Code))
        {
            Transaction.TakeBack();
            Bridge.SendAutomationResponse(Socket, RequestId, false,
                                          FString::Printf(TEXT("The fire director Blueprint %s and the fire's clock and material in %s were written, but %s; the level was left as it was."),
                                                          *Blueprint->GetPathName(), *Plan.Folder, *Why),
                                          Out, Code);
            return;
        }
        Director->Modify();
        Director->Tags.AddUnique(FName(Tag));
        FireSetObject(*Director, Vars::Cells, Look.Cells);
        FireSetObject(*Director, Vars::Clock, Assets.Clock);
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
