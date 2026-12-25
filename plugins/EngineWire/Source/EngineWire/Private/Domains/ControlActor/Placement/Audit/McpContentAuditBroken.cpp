// Copyright (c) 2025 EngineWire Contributors
//
// audit_placement's broken-content kinds (McpAuditFinding.h): what a level shows wrong once it plays, found from
// how each part is set up rather than by looking. t_pose: a skeletal mesh with nothing to animate it (no Anim Blueprint,
// no animation, no leader pose, no physics), so it stands in its bind pose. uv_inversion: a static mesh drawn with a normal
// map whose surface turns its UVs the other way from the binormal sign its vertices store, so that map lights it inside out.
// physics_*: a body that simulates with no collision (it falls through the world), with nothing under it within a
// kilometre (it falls forever), or that starts inside blocking geometry (the solver pushes it out at play start).
// What each part is read here; the judgments are rule set content's (Resources/Rules/content.dl).

#include "Domains/ControlActor/Placement/Audit/McpContentAuditRead.h"

#include "Animation/AnimInstance.h"
#include "Components/ShapeComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Engine/StaticMesh.h"
#if __has_include("Engine/OverlapResult.h")
#include "Engine/OverlapResult.h" // EngineTypes.h held FOverlapResult before
#endif
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "StaticMeshResources.h"
#include "UObject/ObjectKey.h"

namespace McpContentAudit
{
namespace
{
constexpr int32 MaxUvTriangles = 300000;
constexpr double FallDistance = 100000.0; // cm swept straight down for ground

// Whether Part is lit by the signs its mesh stores: a Nanite mesh works its tangents out from its UVs as it is drawn, and a
// material with no normal of its own never asks for them. The warning came for both, and nobody could act on it.
bool ReadsStoredTangents(const UStaticMeshComponent& Part)
{
    const UStaticMesh* Mesh = Part.GetStaticMesh();
    for (int32 Slot = 0; !MCP_STATIC_MESH_NANITE_ENABLED(Mesh) && Slot < Part.GetNumMaterials(); ++Slot)
    {
        const UMaterialInterface* Drawn = Part.GetMaterial(Slot);
        const UMaterial* Base = Drawn ? Drawn->GetMaterial() : nullptr;
        if (Base && Base->bTangentSpaceNormal && Base->HasNormalConnected())
        {
            return true;
        }
    }
    return false;
}

// The share of LOD 0's surface whose UV winding disagrees with its corners' stored binormal sign, by area: slivers no eye
// finds are many of a mesh's triangles. -1 when it keeps no CPU copy of its vertices or is too large to read. Cached per
// mesh and what it was built from.
double FlippedUvShare(const UStaticMesh& Mesh)
{
    static TMap<TObjectKey<UStaticMesh>, TPair<FString, double>> Cache;
    const FStaticMeshRenderData* Render = Mesh.GetRenderData();
    const FString Built = Render ? Render->DerivedDataKey : FString();
    if (const TPair<FString, double>* Known = Cache.Find(&Mesh); Known && Known->Key == Built && !Built.IsEmpty()) // built at runtime: no key
    {
        return Known->Value;
    }
    double Share = -1.0;
    const FStaticMeshLODResources* Lod = Render && Render->LODResources.Num() > 0 ? &Render->LODResources[0] : nullptr;
    FStaticMeshVertexBuffer* Vertices = Lod ? const_cast<FStaticMeshVertexBuffer*>(&Lod->VertexBuffers.StaticMeshVertexBuffer) : nullptr;
    const int32 Corners = Lod ? Lod->IndexBuffer.GetNumIndices() : 0;
    if (Vertices && Vertices->GetTangentData() && Vertices->GetTexCoordData() && Vertices->GetNumTexCoords() > 0 && Corners > 0 && Corners / 3 <= MaxUvTriangles)
    {
        double Flipped = 0.0, Judged = 0.0;
        for (int32 Corner = 0; Corner + 2 < Corners; Corner += 3)
        {
            const uint32 I[3] = {Lod->IndexBuffer.GetIndex(Corner), Lod->IndexBuffer.GetIndex(Corner + 1), Lod->IndexBuffer.GetIndex(Corner + 2)};
            const FVector3f P[3] = {Lod->VertexBuffers.PositionVertexBuffer.VertexPosition(I[0]), Lod->VertexBuffers.PositionVertexBuffer.VertexPosition(I[1]),
                                    Lod->VertexBuffers.PositionVertexBuffer.VertexPosition(I[2])};
            const FVector2f U[3] = {Vertices->GetVertexUV(I[0], 0), Vertices->GetVertexUV(I[1], 0), Vertices->GetVertexUV(I[2], 0)};
            const FVector2f Du1 = U[1] - U[0], Du2 = U[2] - U[0];
            const float UvArea = Du1.X * Du2.Y - Du1.Y * Du2.X;
            const FVector3f Normal = (P[2] - P[0]) ^ (P[1] - P[0]);
            if (FMath::Abs(UvArea) < 1e-10f || Normal.SizeSquared() < 1e-10f)
            {
                continue; // degenerate in UV or in space: no orientation
            }
            // The triangle's own tangent frame from its UVs, and the handedness it implies against its normal.
            const FVector3f Tangent = ((P[1] - P[0]) * Du2.Y - (P[2] - P[0]) * Du1.Y) / UvArea;
            const FVector3f Bitangent = ((P[2] - P[0]) * Du1.X - (P[1] - P[0]) * Du2.X) / UvArea;
            const float Actual = FVector3f::DotProduct(Normal ^ Tangent, Bitangent);
            int32 Stored = 0;
            for (const uint32 Vertex : I)
            {
                Stored += Vertices->VertexTangentZ(Vertex).W < 0.f ? -1 : 1;
            }
            Judged += Normal.Size();
            Flipped += (Actual < 0.f) != (Stored < 0) ? Normal.Size() : 0.0;
        }
        Share = Judged > 0.0 ? Flipped / Judged : 0.0;
    }
    Cache.Add(&Mesh, {Built, Share});
    return Share;
}

bool HasLeader(const USkeletalMeshComponent& Skin)
{
    const FObjectPropertyBase* Leader = FindFProperty<FObjectPropertyBase>(USkinnedMeshComponent::StaticClass(), TEXT("LeaderPoseComponent"));
    Leader = Leader ? Leader : FindFProperty<FObjectPropertyBase>(USkinnedMeshComponent::StaticClass(), TEXT("MasterPoseComponent"));
    const FWeakObjectProperty* WeakLeader = CastField<FWeakObjectProperty>(Leader);
    return WeakLeader ? WeakLeader->GetPropertyValue_InContainer(&Skin).IsValid() : Leader && Leader->GetObjectPropertyValue_InContainer(&Skin);
}

const TCHAR* ModeName(EAnimationMode::Type Mode)
{
    switch (Mode)
    {
    case EAnimationMode::AnimationBlueprint: return TEXT("AnimationBlueprint");
    case EAnimationMode::AnimationSingleNode: return TEXT("AnimationSingleNode");
    default: return TEXT("AnimationCustomMode");
    }
}

McpDatalog::FValue BrokenNumber(int64 V)
{
    return McpDatalog::FValue::Number(V);
}
} // namespace

double PartSize(const UPrimitiveComponent* Part)
{
    return 2.0 * Part->Bounds.BoxExtent.GetMax();
}

void ReadBroken(const AActor& Actor, int32 A, FContentRead& Read)
{
    const TArray<const UPrimitiveComponent*>& Parts = Read.Actors[A].Parts;
    for (int32 P = 0; P < Parts.Num(); ++P)
    {
        const UPrimitiveComponent* Part = Parts[P];
        if (!McpPlacement::IsDrawnPart(Part))
        {
            continue;
        }
        if (Part->GetWorld() && Part->BodyInstance.bSimulatePhysics)
        {
            Read.Facts.Add(TEXT("simulates"), {BrokenNumber(A), BrokenNumber(P), McpDatalog::FValue::Symbol(StaticEnum<ECollisionEnabled::Type>()->GetNameStringByValue(int64(Part->GetCollisionEnabled())))});
        }
        if (const USkeletalMeshComponent* Skin = Cast<USkeletalMeshComponent>(Part); Skin && MCP_SKELETAL_MESH_ASSET(Skin))
        {
            Read.Facts.Add(TEXT("skin"), {BrokenNumber(A), BrokenNumber(P), McpDatalog::FValue::Symbol(ModeName(Skin->GetAnimationMode())), BrokenNumber(HasLeader(*Skin) ? 1 : 0),
                                          BrokenNumber(Skin->AnimClass != nullptr ? 1 : 0), BrokenNumber(Skin->AnimationData.AnimToPlay != nullptr ? 1 : 0), BrokenNumber(Skin->IsSimulatingPhysics() ? 1 : 0)});
        }
        if (const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Part); Static && Static->GetStaticMesh() && ReadsStoredTangents(*Static))
        {
            Read.Facts.Add(TEXT("uv"), {BrokenNumber(A), BrokenNumber(P), McpDatalog::FValue::Float(FlippedUvShare(*Static->GetStaticMesh()))});
        }
    }
}

void Sweep(int32 A, int32 P, FContentRead& Read, TArray<McpDatalog::FFact>& Out)
{
    UPrimitiveComponent* Part = const_cast<UPrimitiveComponent*>(Read.Actors[A].Parts[P]);
    const AActor* Owner = Part->GetOwner();
    UWorld* World = Part->GetWorld();
    FComponentQueryParams ComponentParams(TEXT("McpContentPhysics"), Owner);
    TArray<FHitResult> Hits;
    const FVector Start = Part->GetComponentLocation();
    World->ComponentSweepMulti(Hits, Part, Start, Start - FVector(0.0, 0.0, FallDistance), Part->GetComponentQuat(), ComponentParams);
    const bool bGround = Hits.ContainsByPredicate([](const FHitResult& Hit) { return Hit.bBlockingHit; });
    Out.Add({TEXT("swept"), {BrokenNumber(A), BrokenNumber(P), BrokenNumber(bGround ? 1 : 0)}});
    TArray<FOverlapResult> Overlaps;
    World->ComponentOverlapMulti(Overlaps, Part, Start, Part->GetComponentQuat(), ComponentParams);
    const FCollisionShape Shape = Part->GetCollisionShape();
    // A shape component's shape sits at its location, turned with it; any other part's is its world bounds box,
    // axis-aligned at the bounds centre (UPrimitiveComponent::GetCollisionShape), whatever its pivot.
    const bool bOwnShape = Part->IsA<UShapeComponent>();
    const FVector ShapeAt = bOwnShape ? Start : FVector(Part->Bounds.Origin);
    const FQuat ShapeTurn = bOwnShape ? Part->GetComponentQuat() : FQuat::Identity;
    for (int32 K = 0; K < Overlaps.Num(); ++K)
    {
        UPrimitiveComponent* Other = Overlaps[K].GetComponent();
        if (!Other || Other == Part)
        {
            continue;
        }
        FMTDResult Push;
        const bool bPushed = Other->ComputePenetration(Push, Shape, ShapeAt, ShapeTurn);
        Out.Add({TEXT("push"), {BrokenNumber(A), BrokenNumber(P), BrokenNumber(K), BrokenNumber(Overlaps[K].bBlockingHit ? 1 : 0), McpDatalog::FValue::Float(bPushed ? double(Push.Distance) : -1.0)}});
        Read.Pushes.Add({A, P, K}, {double(Push.Distance), GetNameSafe(Other->GetOwner())});
    }
}

FString BrokenSentence(const FString& Kind, const UPrimitiveComponent& Part, const FContentRead::FPush* Push)
{
    const FString Name = Part.GetName();
    if (Kind == TEXT("physics_no_collision"))
    {
        return FString::Printf(TEXT("'%s' simulates physics with no physics collision: it falls through the world at play start"), *Name);
    }
    if (Kind == TEXT("physics_falls_forever"))
    {
        return FString::Printf(TEXT("'%s' simulates physics with nothing under it for %.0f m: it falls out of the world"), *Name, FallDistance / 100.0);
    }
    if (Kind == TEXT("physics_start_penetration"))
    {
        return FString::Printf(TEXT("'%s' simulates physics and starts %.0f cm inside %s: the solver throws it out at play start"), *Name, Push->Distance, *Push->Other);
    }
    if (Kind == TEXT("t_pose"))
    {
        return FString::Printf(TEXT("'%s' has no Anim Blueprint, animation or leader pose to drive it: it stands in its bind pose in play"), *Name);
    }
    const UStaticMesh* Mesh = CastChecked<UStaticMeshComponent>(&Part)->GetStaticMesh();
    return FString::Printf(TEXT("%.1f%% of %s's surface turns its UVs against the binormal sign its vertices store: the normal map lights that part inside out (recompute tangents, or fix the mirrored UVs)"),
                           FlippedUvShare(*Mesh) * 100.0, *Mesh->GetName());
}
} // namespace McpContentAudit
