// Copyright (c) 2025 EngineWire Contributors
//
// The soil placed in the level (McpSoilDirector.h): one instanced cell per heightfield cell, its top a hair over the
// ground's; a bedrock slab, colliding with bodies but not drawn in game, under the soil's depth; and each body made a
// simulating physics body at the mass the proof used.

#include "Soil/McpSoilDirector.h"

#include "McpPhysicsLook.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Materials/Material.h"
#include "Misc/PackageName.h"

namespace McpSoil
{
namespace
{
constexpr const TCHAR* LookFailed = TEXT("SOIL_LOOK_FAILED");

FVector SoilColour(const FString& Name)
{
    return Name.StartsWith(TEXT("snow")) ? FVector(0.85, 0.88, 0.92) : Name.Contains(TEXT("sand")) ? FVector(0.62, 0.5, 0.32) : FVector(0.32, 0.22, 0.14);
}

UMaterial* SoilMaterial(UEngineWireSubsystem& Bridge, const FString& RequestId, const FString& Folder, const FString& Soil, FString& Why, FString& Code)
{
    const FString Name = TEXT("M_Soil_") + McpPhysicsLook::AssetSafeName(Soil), Path = Folder / Name;
    auto Load = [&Path]() { return LoadObject<UMaterial>(nullptr, *(Path + TEXT(".") + FPackageName::GetShortName(Path)), nullptr, LOAD_NoWarn | LOAD_Quiet); };
    if (UMaterial* Made = Load())
    {
        return Made;
    }
    const TSharedPtr<FJsonObject> Create = MakeShared<FJsonObject>();
    Create->SetStringField(TEXT("subAction"), TEXT("create_material")), Create->SetStringField(TEXT("name"), Name), Create->SetStringField(TEXT("path"), Folder);
    Create->SetBoolField(TEXT("save"), true);
    const TSharedPtr<FJsonObject> Graph = MakeShared<FJsonObject>();
    Graph->SetStringField(TEXT("subAction"), TEXT("build_material_graph")), Graph->SetStringField(TEXT("materialPath"), Path), Graph->SetBoolField(TEXT("save"), true);
    Graph->SetArrayField(TEXT("operations"), {McpPhysicsLook::Colour(TEXT("tint"), TEXT("Tint"), SoilColour(Soil)), McpPhysicsLook::Scalar(TEXT("rough"), TEXT("Roughness"), 0.9),
                                              McpPhysicsLook::Link(TEXT("$tint.RGB"), TEXT("Main.BaseColor")), McpPhysicsLook::Link(TEXT("$rough"), TEXT("Main.Roughness"))});
    const TSharedPtr<FJsonObject> Usage = MakeShared<FJsonObject>();
    Usage->SetStringField(TEXT("subAction"), TEXT("set_material_usage")), Usage->SetStringField(TEXT("assetPath"), Path);
    Usage->SetStringField(TEXT("usage"), TEXT("InstancedStaticMeshes")), Usage->SetBoolField(TEXT("save"), true);
    const bool bOk = McpPhysicsLook::Run(Bridge, RequestId + TEXT("#soil_material"), Create, LookFailed, Why, Code) &&
                     McpPhysicsLook::Run(Bridge, RequestId + TEXT("#soil_graph"), Graph, LookFailed, Why, Code) &&
                     McpPhysicsLook::Run(Bridge, RequestId + TEXT("#soil_usage"), Usage, LookFailed, Why, Code);
    return bOk ? Load() : nullptr;
}
} // namespace

bool BuildSoil(UEngineWireSubsystem& Bridge, const FString& RequestId, UWorld& World, const FSpec& Spec, const FString& Prefix, const FString& Folder, FBuilt& Out,
               FString& Why, FString& Code)
{
    TArray<AActor*> Old;
    for (TActorIterator<AActor> It(&World); It; ++It)
    {
        if (It->Tags.Contains(FName(Tag)) && (It->GetActorLabel() == Prefix + TEXT("_Cells") || It->GetActorLabel() == Prefix + TEXT("_Bedrock")))
        {
            Old.Add(*It);
        }
    }
    for (AActor* Actor : Old)
    {
        World.EditorDestroyActor(Actor, true);
    }
    UMaterial* Material = SoilMaterial(Bridge, RequestId, Folder, Spec.Soil.Name, Why, Code);
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!Material || !Cube)
    {
        Why = Material ? TEXT("the engine's cube mesh does not load") : Why, Code = Material ? FString(LookFailed) : Code;
        return false;
    }
    Out.Material = Material->GetPathName();
    const FVector Corner(Spec.Min.X, Spec.Min.Y, Spec.Top);
    Out.Cells = SpawnActorInEditorWorld<AActor>(AActor::StaticClass(), Corner, FRotator::ZeroRotator, Prefix + TEXT("_Cells"));
    if (!Out.Cells)
    {
        Why = TEXT("the soil's cells could not be placed in the level"), Code = TEXT("SPAWN_FAILED");
        return false;
    }
    Out.Cells->Tags.AddUnique(FName(Tag));
    Out.Ism = NewObject<UInstancedStaticMeshComponent>(Out.Cells, TEXT("SoilCells"), RF_Transactional);
    Out.Ism->SetMobility(EComponentMobility::Movable);
    Out.Cells->SetRootComponent(Out.Ism);
    Out.Cells->AddInstanceComponent(Out.Ism);
    Out.Ism->RegisterComponent();
    Out.Ism->SetStaticMesh(Cube);
    Out.Ism->SetMaterial(0, Material);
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
    AStaticMeshActor* Rock = SpawnActorInEditorWorld<AStaticMeshActor>(AStaticMeshActor::StaticClass(), Mid, FRotator::ZeroRotator, Prefix + TEXT("_Bedrock"));
    UStaticMeshComponent* RockMesh = Rock ? Rock->GetStaticMeshComponent() : nullptr;
    if (!RockMesh)
    {
        Why = TEXT("the soil's bedrock could not be placed in the level"), Code = TEXT("SPAWN_FAILED");
        return false;
    }
    Rock->Tags.AddUnique(FName(Tag));
    RockMesh->SetStaticMesh(Cube);
    RockMesh->SetCollisionProfileName(TEXT("BlockAllDynamic"));
    Rock->SetActorScale3D(FVector(Size.X / 100.0, Size.Y / 100.0, 1.0));
    Rock->SetActorHiddenInGame(true);
    Out.Bedrock = Rock;
    for (const FBody& B : Spec.Bodies)
    {
        UPrimitiveComponent* Prim = Cast<UPrimitiveComponent>(B.Actor->GetRootComponent());
        B.Actor->Modify();
        Prim->SetMobility(EComponentMobility::Movable);
        Prim->SetCollisionProfileName(TEXT("PhysicsActor"));
        Prim->SetSimulatePhysics(true);
        Prim->SetMassOverrideInKg(NAME_None, static_cast<float>(B.MassKg), true);
    }
    return true;
}
} // namespace McpSoil
