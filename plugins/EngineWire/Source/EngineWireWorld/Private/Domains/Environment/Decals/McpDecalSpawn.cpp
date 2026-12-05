// Copyright (c) 2025 EngineWire Contributors
//
// A decal actor laid as place_decals and compile_weathering lay them (McpDecalPlacement.h).

#include "Domains/Environment/Decals/McpDecalPlacement.h"

#include "Components/DecalComponent.h"
#include "Engine/DecalActor.h"
#include "Engine/World.h"

namespace McpDecalPlacement
{
ADecalActor* SpawnDecal(UWorld* World, const FDecalLay& Lay, const FVector& Location, FRotator& InOutRotation, double Scale, const FString& Name)
{
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    ADecalActor* Decal = World->SpawnActor<ADecalActor>(ADecalActor::StaticClass(), FTransform(Location), Params);
    UDecalComponent* Component = Decal ? Decal->GetDecal() : nullptr;
    if (!Component)
    {
        return nullptr;
    }
    // The decal component, the actor's root, holds a pitch of -90 in the class defaults, which SpawnActor composes with
    // a spawn rotation: the rotation is set once the actor exists, and read back.
    Decal->SetActorLocationAndRotation(Location, InOutRotation);
    InOutRotation = Decal->GetActorRotation();
    Component->DecalSize = FVector(Lay.Depth * 0.5, Lay.Height * 0.5 * Scale, Lay.Width * 0.5 * Scale);
    Component->SetDecalMaterial(Lay.Material);
    if (Lay.SortOrder.IsSet())
    {
        Component->SetSortOrder(Lay.SortOrder.GetValue());
    }
    if (Lay.FadeScreenSize.IsSet())
    {
        Component->SetFadeScreenSize(Lay.FadeScreenSize.GetValue());
    }
    Component->MarkRenderStateDirty();
    Decal->SetActorLabel(Name);
    Decal->SetFolderPath(FName(*Lay.Folder));
    // A decal's box straddles the surface by design: the placement checks are told it is deliberate.
    Decal->Tags.Add(FName(TEXT("mcp.decal")));
    Decal->Tags.Add(FName(TEXT("mcp.placement.ok")));
    return Decal;
}

FString NextDecalLabel(const FString& Label, TSet<FString>& Taken, int32& Counter)
{
    FString Name;
    do
    {
        Name = FString::Printf(TEXT("%s_%02d"), *Label, ++Counter);
    } while (Taken.Contains(Name));
    Taken.Add(Name);
    return Name;
}
} // namespace McpDecalPlacement
