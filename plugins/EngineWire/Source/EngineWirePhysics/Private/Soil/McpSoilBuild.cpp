// Copyright (c) 2025 EngineWire Contributors
//
// The soil placed in the level (McpSoilDirector.h): one instanced cell per heightfield cell, its top a hair over the
// ground's; a bedrock slab, colliding with bodies but not drawn in game, under the soil's depth; each body made a
// simulating physics body at the mass the proof used, with a joint of its own to the ground that only turns their
// collision off. All of it runs inside the compile's undo step, so undo puts the bodies' own settings back, and the
// mobility of every component their change to Movable carried along.

#include "Soil/McpSoilDirector.h"

#include "McpPhysicsLook.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Materials/Material.h"
#include "Misc/PackageName.h"
#include "PhysicsEngine/PhysicsConstraintActor.h"
#include "PhysicsEngine/PhysicsConstraintComponent.h"

namespace McpSoil
{
namespace
{
constexpr const TCHAR* LookFailed = TEXT("SOIL_LOOK_FAILED");

FVector SoilColour(const FString& Name)
{
    return Name.StartsWith(TEXT("snow")) ? FVector(0.85, 0.88, 0.92) : Name.Contains(TEXT("sand")) ? FVector(0.62, 0.5, 0.32) : FVector(0.32, 0.22, 0.14);
}

/** One of Prefix's own build: its cells, its bedrock or a body's pass (Prefix_Pass and digits). */
bool SoilBuilt(const FString& Prefix, const FString& Label)
{
    const FString Pass = Prefix + TEXT("_Pass");
    return Label == Prefix + TEXT("_Cells") || Label == Prefix + TEXT("_Bedrock") || (Label.StartsWith(Pass, ESearchCase::CaseSensitive) && Label.Len() > Pass.Len() && Label.RightChop(Pass.Len()).IsNumeric());
}

FString SoilMobility(const USceneComponent& Comp)
{
    return Comp.Mobility == EComponentMobility::Movable ? TEXT("Movable") : Comp.Mobility == EComponentMobility::Stationary ? TEXT("Stationary") : TEXT("Static");
}

/** A body made to simulate at its mass, its settings as they were kept for the reply. Making it Movable makes Movable
 *  every component attached under it that is not yet (MobilityReach) and records none of them: each is recorded here,
 *  so undo and a take-back put it back too, and listed in attached. */
TSharedPtr<FJsonObject> SoilSimulate(const FBody& B, UPrimitiveComponent& Prim)
{
    const TSharedPtr<FJsonObject> Was = MakeShared<FJsonObject>();
    Was->SetStringField(TEXT("mobility"), SoilMobility(Prim));
    Was->SetStringField(TEXT("collisionProfile"), Prim.GetCollisionProfileName().ToString());
    Was->SetBoolField(TEXT("simulatePhysics"), Prim.BodyInstance.bSimulatePhysics);
    if (Prim.BodyInstance.bOverrideMass)
    {
        Was->SetNumberField(TEXT("massKg"), Prim.BodyInstance.GetMassOverride());
    }
    TArray<TSharedPtr<FJsonValue>> Carried;
    for (USceneComponent* Each : MobilityReach(Prim))
    {
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("actor"), Each->GetOwner() ? Each->GetOwner()->GetActorLabel() : FString());
        Row->SetStringField(TEXT("component"), Each->GetName());
        Row->SetStringField(TEXT("mobility"), SoilMobility(*Each));
        Carried.Add(MakeShared<FJsonValueObject>(Row));
        Each->Modify();
    }
    if (Carried.Num() > 0)
    {
        Was->SetArrayField(TEXT("attached"), Carried);
    }
    B.Actor->Modify();
    Prim.Modify();
    Prim.SetMobility(EComponentMobility::Movable);
    Prim.SetCollisionProfileName(TEXT("PhysicsActor"));
    Prim.SetSimulatePhysics(true);
    Prim.SetMassOverrideInKg(NAME_None, static_cast<float>(B.MassKg), true);
    return Was;
}

/** The body's pass through the ground: a joint free on every axis, collision between its ends off. */
bool SoilPass(const FSpec& Spec, const FBody& B, const FString& Label)
{
    APhysicsConstraintActor* Pass = SpawnActorInEditorWorld<APhysicsConstraintActor>(APhysicsConstraintActor::StaticClass(), B.Start, FRotator::ZeroRotator, Label);
    UPhysicsConstraintComponent* Joint = Pass ? Pass->GetConstraintComp() : nullptr;
    if (!Joint)
    {
        return false;
    }
    Pass->Tags.AddUnique(FName(Tag));
    Joint->Modify();
    Joint->ConstraintActor1 = B.Actor;
    Joint->ConstraintActor2 = Spec.Ground;
    Joint->SetLinearXLimit(ELinearConstraintMotion::LCM_Free, 0.0f);
    Joint->SetLinearYLimit(ELinearConstraintMotion::LCM_Free, 0.0f);
    Joint->SetLinearZLimit(ELinearConstraintMotion::LCM_Free, 0.0f);
    Joint->SetAngularSwing1Limit(EAngularConstraintMotion::ACM_Free, 0.0f);
    Joint->SetAngularSwing2Limit(EAngularConstraintMotion::ACM_Free, 0.0f);
    Joint->SetAngularTwistLimit(EAngularConstraintMotion::ACM_Free, 0.0f);
    Joint->ConstraintInstance.SetDisableCollision(true);
    return true;
}
} // namespace

FString SoilMaterialName(const FString& Soil) { return McpPhysicsLook::AssetName(TEXT("M_Soil_") + Soil); }

UMaterial* SoilMaterialAt(const FString& Path) { return LoadObject<UMaterial>(nullptr, *(Path + TEXT(".") + FPackageName::GetShortName(Path)), nullptr, LOAD_NoWarn | LOAD_Quiet); }

TArray<USceneComponent*> MobilityReach(USceneComponent& Root)
{
    // as SetMobility walks them: a component that changes passes the change on to its attach children
    TArray<USceneComponent*> Out;
    TArray<USceneComponent*> Open;
    if (Root.Mobility != EComponentMobility::Movable)
    {
        Open.Add(&Root);
    }
    while (Open.Num() > 0)
    {
        const USceneComponent* Parent = Open.Pop();
        for (USceneComponent* Child : Parent->GetAttachChildren())
        {
            if (Child && Child->Mobility != EComponentMobility::Movable && !Out.Contains(Child))
            {
                Out.Add(Child);
                Open.Add(Child);
            }
        }
    }
    return Out;
}

UMaterial* SoilMaterial(UEngineWireSubsystem& Bridge, const FString& RequestId, const FSoilPlan& Plan, const FString& Soil, bool& bMade, FString& Why, FString& Code)
{
    // Plan.MaterialPath lies inside the caller's paths with room for a material (PlanSoil); one made before is kept, a
    // user's edits to it stand
    const FString& Path = Plan.MaterialPath;
    bMade = false;
    if (UMaterial* Kept = SoilMaterialAt(Path))
    {
        return Kept;
    }
    const TSharedPtr<FJsonObject> Create = MakeShared<FJsonObject>();
    Create->SetStringField(TEXT("subAction"), TEXT("create_material")), Create->SetStringField(TEXT("name"), FPackageName::GetShortName(Path));
    Create->SetStringField(TEXT("path"), Plan.Folder), Create->SetBoolField(TEXT("save"), true);
    const TSharedPtr<FJsonObject> Graph = MakeShared<FJsonObject>();
    Graph->SetStringField(TEXT("subAction"), TEXT("build_material_graph")), Graph->SetStringField(TEXT("materialPath"), Path), Graph->SetBoolField(TEXT("save"), true);
    Graph->SetArrayField(TEXT("operations"), {McpPhysicsLook::Colour(TEXT("tint"), TEXT("Tint"), SoilColour(Soil)), McpPhysicsLook::Scalar(TEXT("rough"), TEXT("Roughness"), 0.9),
                                              McpPhysicsLook::Link(TEXT("$tint.RGB"), TEXT("Main.BaseColor")), McpPhysicsLook::Link(TEXT("$rough"), TEXT("Main.Roughness"))});
    const TSharedPtr<FJsonObject> Usage = MakeShared<FJsonObject>();
    Usage->SetStringField(TEXT("subAction"), TEXT("set_material_usage")), Usage->SetStringField(TEXT("assetPath"), Path);
    Usage->SetStringField(TEXT("usage"), TEXT("InstancedStaticMeshes")), Usage->SetBoolField(TEXT("save"), true);
    if (!McpPhysicsLook::Run(Bridge, RequestId + TEXT("#soil_material"), Create, LookFailed, Why, Code) || !McpPhysicsLook::Run(Bridge, RequestId + TEXT("#soil_graph"), Graph, LookFailed, Why, Code) ||
        !McpPhysicsLook::Run(Bridge, RequestId + TEXT("#soil_usage"), Usage, LookFailed, Why, Code))
    {
        return nullptr;
    }
    bMade = true;
    // a save the caller's paths or the disk refused leaves the package dirty
    UMaterial* Made = SoilMaterialAt(Path);
    if (!Made || Made->GetOutermost()->IsDirty())
    {
        Why = FString::Printf(TEXT("the soil material %s was made but %s"), *Path, Made ? TEXT("could not be saved") : TEXT("does not load"));
        Code = Made ? TEXT("SAVE_FAILED") : LookFailed;
        return nullptr;
    }
    return Made;
}

bool BuildSoil(UWorld& World, const FSpec& Spec, const FSoilPlan& Plan, UMaterial& Material, FBuilt& Out, FString& Why, FString& Code)
{
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, SoilCubePath);
    if (!Cube)
    {
        Why = TEXT("the engine's cube mesh does not load"), Code = LookFailed;
        return false;
    }
    TArray<AActor*> Old;
    for (AActor* Each : McpHandlerUtils::GetAllLevelActors())
    {
        if (Each && Each->GetWorld() == &World && Each->Tags.Contains(FName(Tag)) && SoilBuilt(Plan.Prefix, Each->GetActorLabel()))
        {
            Old.Add(Each);
        }
    }
    for (AActor* Each : Old)
    {
        World.EditorDestroyActor(Each, true);
    }
    Code = TEXT("SPAWN_FAILED");
    const FVector Corner(Spec.Min.X, Spec.Min.Y, Spec.Top);
    Out.Cells = SpawnActorInEditorWorld<AActor>(AActor::StaticClass(), Corner, FRotator::ZeroRotator, Plan.Prefix + TEXT("_Cells"));
    if (!Out.Cells)
    {
        Why = TEXT("the soil's cells could not be placed in the level");
        return false;
    }
    Out.Cells->Tags.AddUnique(FName(Tag));
    Out.Ism = NewObject<UInstancedStaticMeshComponent>(Out.Cells, TEXT("SoilCells"), RF_Transactional);
    Out.Ism->SetMobility(EComponentMobility::Movable);
    Out.Cells->SetRootComponent(Out.Ism);
    Out.Cells->AddInstanceComponent(Out.Ism);
    Out.Ism->RegisterComponent();
    Out.Ism->SetStaticMesh(Cube);
    Out.Ism->SetMaterial(0, &Material);
    Out.Ism->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Out.Cells->SetActorLocation(Corner);
    const FVector Scale(Spec.CellCm / 100.0, Spec.CellCm / 100.0, CellThicknessCm / 100.0);
    for (int32 C = 0; C < Spec.Nx * Spec.Ny; ++C)
    {
        const FVector At(Spec.Min.X + (C % Spec.Nx + 0.5) * Spec.CellCm, Spec.Min.Y + (C / Spec.Nx + 0.5) * Spec.CellCm, CellZ(Spec, 0.0));
        Out.Ism->AddInstance(FTransform(FRotator::ZeroRotator, At, Scale), true);
    }
    Out.Ism->MarkRenderStateDirty();
    // the bedrock: under the soil's depth, as wide as the ground; bodies collide with it (they pass the ground itself)
    const FVector2D Size = FVector2D(Spec.Nx, Spec.Ny) * Spec.CellCm;
    const FVector Mid(Spec.Min.X + 0.5 * Size.X, Spec.Min.Y + 0.5 * Size.Y, Spec.Top - Spec.DepthCm - 50.0);
    AStaticMeshActor* Rock = SpawnActorInEditorWorld<AStaticMeshActor>(AStaticMeshActor::StaticClass(), Mid, FRotator::ZeroRotator, Plan.Prefix + TEXT("_Bedrock"));
    UStaticMeshComponent* RockMesh = Rock ? Rock->GetStaticMeshComponent() : nullptr;
    if (!RockMesh)
    {
        Why = TEXT("the soil's bedrock could not be placed in the level");
        return false;
    }
    Rock->Tags.AddUnique(FName(Tag));
    RockMesh->SetStaticMesh(Cube);
    RockMesh->SetCollisionProfileName(TEXT("BlockAllDynamic"));
    Rock->SetActorScale3D(FVector(Size.X / 100.0, Size.Y / 100.0, 1.0));
    Rock->SetActorHiddenInGame(true);
    Out.Bedrock = Rock;
    for (int32 K = 0; K < Spec.Bodies.Num(); ++K)
    {
        const FBody& B = Spec.Bodies[K];
        Out.Before.Add(SoilSimulate(B, *CastChecked<UPrimitiveComponent>(B.Actor->GetRootComponent())));
        if (!SoilPass(Spec, B, FString::Printf(TEXT("%s_Pass%d"), *Plan.Prefix, K)))
        {
            Why = FString::Printf(TEXT("'%s''s pass through the ground could not be placed in the level"), *B.Name);
            return false;
        }
    }
    Code.Reset();
    return true;
}
} // namespace McpSoil
