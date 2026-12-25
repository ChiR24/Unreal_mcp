#pragma once
#include "Engine/StaticMeshActor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpPlacement
{
struct FOriginalPlacement
{
    TWeakObjectPtr<AStaticMeshActor> Actor;
    TWeakObjectPtr<ULevel> Level;
    TWeakObjectPtr<UStaticMeshComponent> Component;
    TWeakObjectPtr<UStaticMesh> Mesh;
    TArray<TWeakObjectPtr<UMaterialInterface>> Overrides;
    FTransform Transform;
    TArray<FName> Tags;
    FString Label;
    explicit FOriginalPlacement(AStaticMeshActor* A) : Actor(A), Level(A->GetLevel()), Component(A->GetStaticMeshComponent()), Mesh(Component->GetStaticMesh()),
        Transform(A->GetActorTransform()), Tags(A->Tags), Label(A->GetActorLabel()) {
        for (UMaterialInterface* Material : Component->OverrideMaterials) Overrides.Add(Material);
    }
    bool Current(const UWorld* World) const {
        const AStaticMeshActor* A = Actor.Get();
        if (!A || !Component.IsValid() || A->GetStaticMeshComponent() != Component.Get() ||
            Component->OverrideMaterials.Num() != Overrides.Num()) return false;
        for (int32 I = 0; I < Overrides.Num(); ++I) {
            if (Overrides[I].IsStale() || Overrides[I].Get() != Component->OverrideMaterials[I]) return false;
        }
        return World && A->GetWorld() == World && Level.IsValid() && A->GetLevel() == Level.Get() && Mesh.IsValid() &&
            Component->GetStaticMesh() == Mesh.Get() &&
            A->GetActorTransform().Equals(Transform, 0.0) && A->Tags == Tags && A->GetActorLabel() == Label &&
            McpCapabilityPrincipal::ActiveRequestPermitsObject(A);
    }
};
}
