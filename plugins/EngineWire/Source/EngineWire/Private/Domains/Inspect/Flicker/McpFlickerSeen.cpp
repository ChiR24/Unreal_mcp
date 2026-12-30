// McpFlickerSeen.cpp: what stands at a flickering spot, and what makes a whole view flicker (McpFlicker.h).
#include "Domains/Inspect/Flicker/McpFlicker.h"

#include "CollisionQueryParams.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/ControlActor/Placement/Coplanar/McpCoplanarFaces.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/MaterialAuthoring/McpMatEditStep.h"
#include "Engine/BlendableInterface.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "SceneView.h"
#include "StaticMeshResources.h"
#include "UObject/UObjectIterator.h"
#include MCP_HIT_RESULT_HEADER

namespace McpFlicker
{
namespace SeenParts
{
// How much of Line it takes from From to the triangle A, B, C; above 1 where it is not met. Its back is met with bBack only: the
// engine draws it for two-sided materials alone, so one looks through the open side of a room.
double Met(const FVector& From, const FVector& Line, const FVector& A, const FVector& B, const FVector& C, bool bBack)
{
    const FVector AB = B - A, AC = C - A, Beside = Line ^ AC;
    const double Facing = AB | Beside; // below zero for the front
    if (Facing == 0.0 || (Facing > 0.0 && !bBack))
    {
        return 2.0;
    }
    const FVector In = From - A, Turned = In ^ AB;
    const double U = (In | Beside) / Facing, V = (Line | Turned) / Facing, T = (AC | Turned) / Facing;
    return U >= 0.0 && V >= 0.0 && U + V <= 1.0 && T >= 0.0 ? T : 2.0;
}

// Every triangle of Lod, standing at Place, that Line meets.
void Meet(const UStaticMeshComponent& Part, const FStaticMeshLODResources& Lod, const FTransform& Place, const FVector& From, const FVector& Line, TArray<FSurface>& Out)
{
    const FVector LocalFrom = Place.InverseTransformPosition(From), LocalLine = Place.InverseTransformVector(Line);
    const FPositionVertexBuffer& Points = Lod.VertexBuffers.PositionVertexBuffer;
    const FIndexArrayView Corners = Lod.IndexBuffer.GetArrayView();
    for (const FStaticMeshSection& Section : Lod.Sections)
    {
        const UMaterialInterface* Material = Part.GetMaterial(Section.MaterialIndex);
        const bool bBack = Material && Material->IsTwoSided();
        const uint32 End = FMath::Min(Section.FirstIndex + 3 * Section.NumTriangles, uint32(Corners.Num()));
        for (uint32 At = Section.FirstIndex; At + 2 < End; At += 3)
        {
            const FVector A(Points.VertexPosition(Corners[At])), B(Points.VertexPosition(Corners[At + 1])), C(Points.VertexPosition(Corners[At + 2]));
            const double Share = Met(LocalFrom, LocalLine, A, B, C, bBack);
            if (Share <= 1.0)
            {
                const FVector Corner = Place.TransformPosition(A);
                Out.Add({&Part, Material, Share * Line.Size(), From + Share * Line,
                         ((Place.TransformPosition(C) - Corner) ^ (Place.TransformPosition(B) - Corner)).GetSafeNormal(), Section.MaterialIndex});
            }
        }
    }
}
} // namespace SeenParts

TArray<FSurface> Along(UWorld& World, const FVector& From, const FVector& Line, const AActor* Of)
{
    using namespace SeenParts;
    TArray<FSurface> Out;
    const FVector To = From + Line;
    const auto Crosses = [&From, &To, &Line](const FBox& Box) { return FMath::LineBoxIntersection(Box, From, To, Line); };
    const FCollisionQueryParams Params(FName(TEXT("McpFlicker")), true);
    FHitResult Hit;
    for (TObjectIterator<UPrimitiveComponent> It; It; ++It)
    {
        if ((Of && It->GetOwner() != Of) || It->GetWorld() != &World || !McpPlacement::IsDrawnPart(*It) || (It->GetOwner() && It->GetOwner()->IsHidden()) || !Crosses(It->Bounds.GetBox()))
        {
            continue;
        }
        const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(*It);
        const FStaticMeshRenderData* Drawn = Static && Static->GetStaticMesh() ? Static->GetStaticMesh()->GetRenderData() : nullptr;
        const FStaticMeshLODResources* Lod = Drawn && Drawn->LODResources.Num() > 0 ? &Drawn->LODResources[0] : nullptr;
        if (It->IsA<USkinnedMeshComponent>() || It->IsA<USplineMeshComponent>()) // drawn away from their mesh's own shape: as they collide
        {
            if (It->LineTraceComponent(Hit, From, To, Params))
            {
                Out.Add({*It, It->GetNumMaterials() == 1 ? It->GetMaterial(0) : nullptr, Hit.Distance, Hit.ImpactPoint, Hit.ImpactNormal}); // which of several is not told
            }
        }
        else if (Lod && Lod->VertexBuffers.PositionVertexBuffer.GetVertexData())
        {
            const UInstancedStaticMeshComponent* Instanced = Cast<UInstancedStaticMeshComponent>(Static);
            FTransform Place = Static->GetComponentTransform();
            for (int32 Index = 0; Index < (Instanced ? Instanced->GetInstanceCount() : 1); ++Index)
            {
                if (!Instanced || (Instanced->GetInstanceTransform(Index, Place, true) && Crosses(Static->GetStaticMesh()->GetBoundingBox().TransformBy(Place))))
                {
                    Meet(*Static, *Lod, Place, From, Line, Out);
                }
            }
        }
    }
    // A landscape has no triangles to read here; it collides as it is drawn.
    if (!Of && World.LineTraceSingleByChannel(Hit, From, To, ECC_Visibility, Params) && Hit.GetComponent() && !Hit.GetComponent()->IsA<UMeshComponent>() &&
        !McpPlacement::DrawsNothing(*Hit.GetComponent(), Hit.ImpactPoint))
    {
        Out.Add({Hit.GetComponent(), nullptr, Hit.Distance, Hit.ImpactPoint, Hit.ImpactNormal});
    }
    Out.Sort([](const FSurface& A, const FSurface& B) { return A.Distance < B.Distance; });
    // What stands in a level outside the caller's paths is neither named nor looked behind.
    const int32 Withheld = Out.IndexOfByPredicate([](const FSurface& Each) { return !McpCapabilityPrincipal::ActiveRequestPermitsObject(Each.Part); });
    Out.SetNum(Withheld == INDEX_NONE ? Out.Num() : Withheld);
    return Out;
}

bool InOnePlane(const FSurface& A, const FSurface& B)
{
    return FMath::Abs((B.At - A.At) | A.Normal) < McpCoplanar::McpCoplanarPlaneTolerance && FMath::Abs(A.Normal | B.Normal) > 0.99;
}

TArray<FVector> PlanesInView(UWorld& World, const FSceneView& View, double Seconds)
{
    TSet<AActor*> Shown;
    for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
    {
        if (It->GetWorld() == &World && It->GetOwner() && McpPlacement::IsDrawnPart(*It) && View.ViewFrustum.IntersectBox(It->Bounds.Origin, It->Bounds.BoxExtent))
        {
            Shown.Add(It->GetOwner());
        }
    }
    const TArray<AActor*> Focus = Shown.Array();
    McpCoplanar::FMcpCoplanarLimit Limit(Seconds), Reading(0.6 * Seconds); // some of it is left for comparing what was read
    const TArray<McpCoplanar::FMcpCoplanarPiece> Pieces = McpCoplanar::CollectPieces(&World, FString(), &Focus, nullptr, &Reading);
    TArray<FVector> Out;
    for (const McpCoplanar::FMcpCoplanarPair& Pair : McpCoplanar::FindVisiblePairs(&World, Pieces, true, &Limit))
    {
        Out.Add(Pair.PatchCenter);
    }
    return Out;
}

TArray<FString> Reasons(const FSceneView& View, FString& OutSmoothing)
{
    TArray<FString> Out;
    FBlendableEntry* Next = nullptr;
    while (const FPostProcessMaterialNode* Effect = View.FinalPostProcessSettings.BlendableManager.IterateBlendables<FPostProcessMaterialNode>(Next))
    {
        const UMaterialInterface* Material = Effect->GetMaterialInterface();
        const FString Shakes = Material && Material->GetMaterial() ? McpMaterialAuthoringHandlers::McpShakes(*Material->GetMaterial(), Effect->GetLocation()) : FString();
        if (!Shakes.IsEmpty())
        {
            Out.AddUnique(FString::Printf(TEXT("%s: %s"), McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(Material) ? *Material->GetPathName() : TEXT("A screen effect"), *Shakes));
        }
    }
    const IConsoleVariable* Guard = IConsoleManager::Get().FindConsoleVariable(TEXT("r.TSR.ShadingRejection.Flickering"));
    const EAntiAliasingMethod Method = View.AntiAliasingMethod;
    const bool bUnguarded = Method == AAM_TSR && Guard && Guard->GetInt() == 0;
    OutSmoothing = Method == AAM_TSR ? (bUnguarded ? TEXT("TSR without its flicker protection") : TEXT("TSR")) : Method == AAM_TemporalAA ? TEXT("TAA")
        : Method == AAM_FXAA ? TEXT("FXAA") : Method == AAM_None ? TEXT("none") : TEXT("MSAA or SMAA");
    if (bUnguarded)
    {
        Out.Add(TEXT("At this Anti-Aliasing quality TSR runs without its flicker protection, so fine lines and patterns shimmer: r.TSR.ShadingRejection.Flickering 1 "
                     "(control_editor console_command to try it) turns it on; in DefaultEngine.ini under [SystemSettings] it holds at every quality."));
    }
    else if (Method != AAM_TSR && Method != AAM_TemporalAA)
    {
        Out.Add(FString::Printf(TEXT("The picture is smoothed by %s, which knows one frame only, so fine edges crawl: r.AntiAliasingMethod 4 (TSR) or 2 (TAA) holds them still."), *OutSmoothing));
    }
    return Out;
}
} // namespace McpFlicker
