// Copyright (c) 2025 EngineWire Contributors
//
// decompile_placement's ties to the level (McpPlacementGraph.h): the actors a call names, the rules' own actor, and the
// proof that what the rules spawned is what was placed.

#include "Decompile/McpPlacementGraph.h"

#if MCP_HAS_PCG
#include "Components/BoxComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpPlacement
{
namespace
{
// Each instance against the nearest of the same mesh in the other set: the farthest such, both ways. From the placed
// side, two instances with one nearest spawned are counted (Shared): with equal counts, none shared is a one-to-one
// match, so two near-duplicates cannot both pass on one spawned instance while another lies elsewhere.
void Nearest(const TMap<FName, TArray<FTransform>>& From, const TMap<FName, TArray<FTransform>>& To, bool bFromPlaced, FProof& Out)
{
    for (const TPair<FName, TArray<FTransform>>& Group : From)
    {
        const TArray<FTransform>* Others = To.Find(Group.Key);
        TSet<const FTransform*> Taken;
        for (const FTransform& A : Group.Value)
        {
            const FTransform* Best = nullptr;
            for (const FTransform& B : Others ? *Others : TArray<FTransform>())
            {
                Best = !Best || FVector::DistSquared(A.GetLocation(), B.GetLocation()) < FVector::DistSquared(A.GetLocation(), Best->GetLocation()) ? &B : Best;
            }
            bool bShared = false;
            Taken.Add(Best, &bShared);
            Out.Shared += bFromPlaced && Best && bShared ? 1 : 0;
            const double Off = Best ? FVector::Dist(A.GetLocation(), Best->GetLocation()) : TNumericLimits<double>::Max();
            if (Off > Out.Position || Out.WorstMesh.IsNone())
            {
                Out.WorstMesh = Group.Key;
                Out.bWorstPlaced = bFromPlaced;
                Out.WorstAt = A.GetLocation();
                Out.WorstNearest = Best ? Best->GetLocation() : A.GetLocation();
            }
            Out.Position = FMath::Max(Out.Position, Off);
            Out.Angle = Best ? FMath::Max(Out.Angle, FMath::RadiansToDegrees(A.GetRotation().AngularDistance(Best->GetRotation()))) : Out.Angle;
            Out.Scale = Best ? FMath::Max(Out.Scale, (A.GetScale3D() - Best->GetScale3D()).GetAbsMax()) : Out.Scale;
        }
    }
}

} // namespace

FProof Prove(const AActor& Rules, const TMap<FName, TArray<FTransform>>& Placed)
{
    TMap<FName, TArray<FTransform>> Spawned;
    TArray<UInstancedStaticMeshComponent*> Components;
    const_cast<AActor&>(Rules).GetComponents<UInstancedStaticMeshComponent>(Components);
    for (const UInstancedStaticMeshComponent* Component : Components)
    {
        TArray<FTransform>& Into = Spawned.FindOrAdd(Component->GetStaticMesh() ? FName(*Component->GetStaticMesh()->GetPathName()) : NAME_None);
        for (int32 Index = 0; Index < Component->GetInstanceCount(); ++Index)
        {
            Component->GetInstanceTransform(Index, Into.AddDefaulted_GetRef(), true);
        }
    }
    FProof Out;
    TSet<FName> Meshes;
    for (const TPair<FName, TArray<FTransform>>& Each : Placed) { Meshes.Add(Each.Key); Out.Expected += Each.Value.Num(); }
    for (const TPair<FName, TArray<FTransform>>& Each : Spawned) { Meshes.Add(Each.Key); Out.Spawned += Each.Value.Num(); }
    for (const FName& Mesh : Meshes)
    {
        const TArray<FTransform>* A = Placed.Find(Mesh);
        const TArray<FTransform>* B = Spawned.Find(Mesh);
        if ((A ? A->Num() : 0) != (B ? B->Num() : 0)) Out.Meshes.Add(Mesh.ToString());
    }
    Nearest(Placed, Spawned, true, Out);
    Nearest(Spawned, Placed, false, Out);
    return Out;
}

TArray<AStaticMeshActor*> Selected(UWorld* World, const TSharedPtr<FJsonObject>& Payload)
{
    TSet<FString> Labels;
    const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
    if (Payload->TryGetArrayField(TEXT("actors"), Names))
    {
        for (const TSharedPtr<FJsonValue>& Each : *Names) Labels.Add(Each->AsString());
    }
    const FString Tag = GetJsonStringField(Payload, TEXT("tag"), FString());
    const FString Folder = GetJsonStringField(Payload, TEXT("folder"), FString());
    TArray<AStaticMeshActor*> Out;
    for (TActorIterator<AStaticMeshActor> It(World); It; ++It)
    {
        const bool bNamed = Labels.Contains(It->GetActorLabel()) || Labels.Contains(It->GetName());
        const bool bTagged = !Tag.IsEmpty() && It->Tags.Contains(FName(*Tag));
        const FString Path = It->GetFolderPath().ToString();
        const bool bFiled = !Folder.IsEmpty() && (Path == Folder || Path.StartsWith(Folder + TEXT("/")));
        // A restricted caller decompiles, and with replace deletes, only actors in the levels its paths hold.
        if ((bNamed || bTagged || bFiled) && It->GetStaticMeshComponent() && It->GetStaticMeshComponent()->GetStaticMesh()
            && McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
        {
            Out.Add(*It);
        }
    }
    return Out;
}

// The rules' own actor: a box round the originals gives its PCG component bounds.
AActor* RulesActor(UWorld* World, const FString& Name, const FBox& Bounds)
{
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transactional;
    AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform(Bounds.GetCenter()), Params);
    UBoxComponent* Box = Actor ? NewObject<UBoxComponent>(Actor, TEXT("RulesBounds"), RF_Transactional) : nullptr;
    if (!Box) return nullptr;
    Box->SetBoxExtent(Bounds.GetExtent() + FVector(100.0));
    Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Box->SetHiddenInGame(true);
    Actor->SetRootComponent(Box);
    Actor->AddInstanceComponent(Box);
    Box->RegisterComponent();
    Actor->SetActorLocation(Bounds.GetCenter());
    Actor->SetActorLabel(Name);
    Actor->SetFolderPath(TEXT("Decompiled"));
    Actor->Tags.AddUnique(RulesTag);
    return Actor;
}

} // namespace McpPlacement
#endif
