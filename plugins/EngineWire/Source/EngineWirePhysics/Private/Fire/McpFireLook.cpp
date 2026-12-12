// Copyright (c) 2025 EngineWire Contributors
//
// The fire's look (McpFireDirector.h): one instance per cell of an instanced plane laid on the ground, its custom
// data 0 the cell's ignition on the fire clock (game seconds; 1e9 for not yet). The clock is a Material Parameter
// Collection's scalar, so the editor shows the fire as it stands at a preview time and the running game moves it.
// The collection and the material are made through EngineWire's own material actions:
//   age     = FireClock - ignition
//   front   = saturate(age * Rise)                     (the flame arriving)
//   out     = saturate((age - FlameSeconds) / FadeSeconds)  (the flame dying back)
//   colour  = lerp(FuelColour, CharColour, front); emissive = FireColour * (front - out) * Glow.

#include "Fire/McpFireDirector.h"

#include "McpPhysicsLook.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/PackageName.h"

namespace McpFire
{
namespace
{
const TCHAR* const FireLookFailed = TEXT("FIRE_LOOK_FAILED");

template <typename TAsset> TAsset* LoadMade(const FString& Path) { return LoadObject<TAsset>(nullptr, *(Path + TEXT(".") + FPackageName::GetShortName(Path)), nullptr, LOAD_NoWarn | LOAD_Quiet); }

bool FireMaterial(UEngineWireSubsystem& Bridge, const FString& RequestId, const FString& Folder, const FString& Name, UMaterialParameterCollection& Clock, FString& Why, FString& Code)
{
    const FString Path = Folder / Name;
    if (LoadMade<UMaterial>(Path))
    {
        return true;
    }
    const TSharedPtr<FJsonObject> Create = MakeShared<FJsonObject>();
    Create->SetStringField(TEXT("subAction"), TEXT("create_material"));
    Create->SetStringField(TEXT("name"), Name);
    Create->SetStringField(TEXT("path"), Folder);
    Create->SetStringField(TEXT("blendMode"), TEXT("Opaque"));
    Create->SetStringField(TEXT("shadingModel"), TEXT("DefaultLit"));
    Create->SetBoolField(TEXT("save"), true);
    if (!McpPhysicsLook::Run(Bridge, RequestId + TEXT("#fire_material"), Create, FireLookFailed, Why, Code))
    {
        return false;
    }
    using McpPhysicsLook::Link;
    using McpPhysicsLook::Math;
    using McpPhysicsLook::Scalar;
    using McpPhysicsLook::Colour;
    const TArray<TSharedPtr<FJsonValue>> Ops = {
        MakeShared<FJsonValueObject>(McpPhysicsLook::Edit(TEXT("add_material_node"), TEXT("clock"), [&](FJsonObject& O) {
            O.SetStringField(TEXT("nodeType"), TEXT("CollectionParameter")), O.SetStringField(TEXT("collectionPath"), Clock.GetPathName()), O.SetStringField(TEXT("name"), Vars::ClockName);
        })),
        MakeShared<FJsonValueObject>(McpPhysicsLook::Edit(TEXT("add_material_node"), TEXT("lit"), [&](FJsonObject& O) {
            O.SetStringField(TEXT("nodeType"), TEXT("PerInstanceCustomData"));
            const TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();
            Props->SetNumberField(TEXT("DataIndex"), 0);
            O.SetObjectField(TEXT("properties"), Props);
        })),
        Scalar(TEXT("rise"), TEXT("Rise"), 3.0), Scalar(TEXT("flame"), TEXT("FlameSeconds"), 1.2), Scalar(TEXT("fade"), TEXT("FadeSeconds"), 1.0),
        Scalar(TEXT("glow"), TEXT("Glow"), 25.0), Scalar(TEXT("rough"), TEXT("Roughness"), 0.95),
        Colour(TEXT("fuel"), TEXT("FuelColour"), FVector(0.32, 0.36, 0.12)), Colour(TEXT("char"), TEXT("CharColour"), FVector(0.02, 0.018, 0.016)),
        Colour(TEXT("fire"), TEXT("FireColour"), FVector(1.0, 0.35, 0.05)),
        Math(TEXT("age"), TEXT("Subtract")), Math(TEXT("lift"), TEXT("Multiply")), Math(TEXT("front"), TEXT("Clamp")), Math(TEXT("past"), TEXT("Subtract")),
        Math(TEXT("ratio"), TEXT("Divide")), Math(TEXT("out"), TEXT("Clamp")), Math(TEXT("burning"), TEXT("Subtract")), Math(TEXT("colour"), TEXT("Lerp")),
        Math(TEXT("hot"), TEXT("Multiply")), Math(TEXT("emissive"), TEXT("Multiply")),
        Link(TEXT("$clock"), TEXT("$age.A")), Link(TEXT("$lit"), TEXT("$age.B")),
        Link(TEXT("$age"), TEXT("$lift.A")), Link(TEXT("$rise"), TEXT("$lift.B")), Link(TEXT("$lift"), TEXT("$front.Input")),
        Link(TEXT("$age"), TEXT("$past.A")), Link(TEXT("$flame"), TEXT("$past.B")), Link(TEXT("$past"), TEXT("$ratio.A")), Link(TEXT("$fade"), TEXT("$ratio.B")),
        Link(TEXT("$ratio"), TEXT("$out.Input")), Link(TEXT("$front"), TEXT("$burning.A")), Link(TEXT("$out"), TEXT("$burning.B")),
        Link(TEXT("$fuel.RGB"), TEXT("$colour.A")), Link(TEXT("$char.RGB"), TEXT("$colour.B")), Link(TEXT("$front"), TEXT("$colour.Alpha")),
        Link(TEXT("$fire.RGB"), TEXT("$hot.A")), Link(TEXT("$burning"), TEXT("$hot.B")), Link(TEXT("$hot"), TEXT("$emissive.A")), Link(TEXT("$glow"), TEXT("$emissive.B")),
        Link(TEXT("$colour"), TEXT("Main.BaseColor")), Link(TEXT("$emissive"), TEXT("Main.EmissiveColor")), Link(TEXT("$rough"), TEXT("Main.Roughness"))};
    const TSharedPtr<FJsonObject> Build = MakeShared<FJsonObject>();
    Build->SetStringField(TEXT("subAction"), TEXT("build_material_graph"));
    Build->SetStringField(TEXT("materialPath"), Path);
    Build->SetArrayField(TEXT("operations"), Ops);
    Build->SetBoolField(TEXT("save"), true);
    if (!McpPhysicsLook::Run(Bridge, RequestId + TEXT("#fire_graph"), Build, FireLookFailed, Why, Code))
    {
        Why = FString::Printf(TEXT("the fire material %s was not built: %s"), *Path, *Why);
        return false;
    }
    // the cells are instances: flagged here, so the shaders are made once and Play and a cooked game draw it too
    const TSharedPtr<FJsonObject> Usage = MakeShared<FJsonObject>();
    Usage->SetStringField(TEXT("subAction"), TEXT("set_material_usage"));
    Usage->SetStringField(TEXT("assetPath"), Path);
    Usage->SetStringField(TEXT("usage"), TEXT("InstancedStaticMeshes"));
    Usage->SetBoolField(TEXT("save"), true);
    return McpPhysicsLook::Run(Bridge, RequestId + TEXT("#fire_usage"), Usage, FireLookFailed, Why, Code);
}
} // namespace

bool ApplyLook(UEngineWireSubsystem& Bridge, const FString& RequestId, UWorld& World, const FGrid& G, const FString& Folder, const FString& Label, const TArray<double>& Preview,
               double TimeScale, double PreviewSeconds, FLook& Out, FString& Why, FString& Code)
{
    const FString ClockName = McpPhysicsLook::AssetName(TEXT("MPC_Fire_") + Label), MaterialName = McpPhysicsLook::AssetName(TEXT("M_Fire_") + Label);
    // the clock, its default the preview time, so the editor shows the fire as it stands then
    const TSharedPtr<FJsonObject> Collection = MakeShared<FJsonObject>();
    Collection->SetStringField(TEXT("subAction"), TEXT("create_parameter_collection"));
    Collection->SetStringField(TEXT("name"), ClockName);
    Collection->SetStringField(TEXT("path"), Folder);
    const TSharedPtr<FJsonObject> ClockRow = MakeShared<FJsonObject>();
    ClockRow->SetStringField(TEXT("name"), Vars::ClockName);
    ClockRow->SetNumberField(TEXT("default"), PreviewSeconds);
    Collection->SetArrayField(TEXT("scalars"), {MakeShared<FJsonValueObject>(ClockRow)});
    Collection->SetBoolField(TEXT("save"), true);
    if (!McpPhysicsLook::Run(Bridge, RequestId + TEXT("#fire_clock"), Collection, FireLookFailed, Why, Code))
    {
        return false;
    }
    Out.Clock = LoadMade<UMaterialParameterCollection>(Folder / ClockName);
    if (!Out.Clock || !FireMaterial(Bridge, RequestId, Folder, MaterialName, *Out.Clock, Why, Code))
    {
        Why = Out.Clock ? Why : TEXT("the fire clock's collection was made but does not load"), Code = Out.Clock ? Code : FString(FireLookFailed);
        return false;
    }
    UMaterial* Material = LoadMade<UMaterial>(Folder / MaterialName);
    UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    if (!Material || !Plane)
    {
        Why = Material ? TEXT("the engine's plane mesh does not load") : TEXT("the fire material was built but does not load"), Code = FireLookFailed;
        return false;
    }
    Out.Material = Material->GetPathName();
    // the cells' actor: found by its label, else placed; its instanced mesh rebuilt
    for (TActorIterator<AActor> It(&World); It && !Out.Actor; ++It)
    {
        Out.Actor = It->GetActorLabel() == Label ? *It : nullptr;
    }
    Out.Actor = Out.Actor ? Out.Actor : SpawnActorInEditorWorld<AActor>(AActor::StaticClass(), G.Origin, FRotator::ZeroRotator, Label);
    if (!Out.Actor)
    {
        Why = TEXT("the fire's cells could not be placed in the level"), Code = TEXT("SPAWN_FAILED");
        return false;
    }
    Out.Actor->Modify();
    Out.Actor->Tags.AddUnique(FName(Tag));
    Out.Cells = Out.Actor->FindComponentByClass<UInstancedStaticMeshComponent>();
    if (!Out.Cells)
    {
        Out.Cells = NewObject<UInstancedStaticMeshComponent>(Out.Actor, TEXT("FireCells"), RF_Transactional);
        Out.Cells->SetMobility(EComponentMobility::Movable);
        Out.Actor->SetRootComponent(Out.Cells);
        Out.Actor->AddInstanceComponent(Out.Cells);
        Out.Cells->RegisterComponent();
    }
    Out.Cells->Modify();
    Out.Cells->ClearInstances();
    Out.Cells->SetStaticMesh(Plane);
    Out.Cells->SetMaterial(0, Material);
    Out.Cells->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Out.Cells->SetCastShadow(false);
#if MCP_HAS_ISM_SET_NUM_CUSTOM_DATA_FLOATS
    Out.Cells->SetNumCustomDataFloats(1);
#else
    Out.Cells->NumCustomDataFloats = 1; // no instances yet, so no instance data to resize
#endif
    Out.Actor->SetActorLocation(G.Origin);
    const double Side = 0.98 * G.CellCm / 100.0;
    for (int32 C = 0; C < G.Num(); ++C)
    {
        const TGround<double>& Gr = G.Ground[C];
        const FVector Up = FVector(-Gr.Gx, -Gr.Gy, 1.0).GetSafeNormal();
        const bool bShown = G.Fuel[C] >= 0;
        const FVector Where = bShown ? G.Centre(C) : FVector(G.Origin.X + (C % G.Nx) * G.CellCm, G.Origin.Y + (C / G.Nx) * G.CellCm, G.Origin.Z);
        const FTransform At(FRotationMatrix::MakeFromZ(Up).Rotator(), Where + Up * 2.0, FVector(bShown ? Side : 0.001));
        const int32 Index = Out.Cells->AddInstance(At, true);
        Out.Cells->SetCustomDataValue(Index, 0, Preview.IsValidIndex(C) && Preview[C] < Never ? Preview[C] / TimeScale : Never, false);
    }
    Out.Cells->MarkRenderStateDirty();
    Out.Actor->MarkPackageDirty();
    return true;
}
} // namespace McpFire
