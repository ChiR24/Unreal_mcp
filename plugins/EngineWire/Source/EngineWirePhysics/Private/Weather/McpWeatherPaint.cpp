// Copyright (c) 2025 EngineWire Contributors
//
// The weather written where a material can read it (McpWeather.h): each surface's per-instance vertex colours, as the
// Mesh Paint tool keeps them (the component's LOD override colours, saved with the level, one per LOD). Each vertex
// takes the area-weighted mean of its own component's sites near it that face its way; snow goes to R (its depth over
// the depth scale), wetness to G, and the other channels are kept.

#include "Weather/McpWeather.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "GameFramework/Actor.h"
#include "RenderingThread.h"
#include "StaticMeshComponentLODInfo.h"
#include "StaticMeshResources.h"

namespace McpWeather
{
namespace
{
/** The weather value at a vertex: sites near it facing its way, weighted by area and by how alike they face. */
double ValueAt(const FGrid& Grid, const FVector& P, const FVector& N, bool bSnow, bool& bFound)
{
    double Sum = 0.0, Weight = 0.0;
    Grid.Near(P, [&](int32 I) {
        const FSite& S = Grid.Sites[I];
        const double Alike = FVector::DotProduct(S.Normal, N);
        if (Alike > 0.5)
        {
            const double W = S.Area * Alike / (1.0 + FVector::Dist(S.Pos, P) / Grid.Radius);
            Sum += W * (bSnow ? S.SnowCm : S.Wetness);
            Weight += W;
        }
    });
    bFound = Weight > 0.0;
    return bFound ? Sum / Weight : 0.0;
}

uint8 Quantize(double Value) { return static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Value * 255.0), 0, 255)); }
} // namespace

int32 Paint(const FField& Field, const FPrecip& Precip, double DepthScaleCm, TArray<TSharedPtr<FJsonValue>>& Rows)
{
    int32 Painted = 0;
    for (int32 C = 0; C < Field.Components.Num(); ++C)
    {
        UStaticMeshComponent* Mesh = Field.Components[C];
        const UStaticMesh* Static = Mesh->GetStaticMesh();
        const FStaticMeshRenderData* Render = Static ? Static->GetRenderData() : nullptr;
        if (!Render)
        {
            continue;
        }
        const FGrid Grid(Field.Sites, FMath::Max(1.0, Field.Spacing), C);
        const FTransform& ToWorld = Mesh->GetComponentTransform();
        const FMatrix NormalMatrix = ToWorld.ToMatrixWithScale().Inverse().GetTransposed();
        Mesh->Modify();
        Mesh->SetLODDataCount(Render->LODResources.Num(), Render->LODResources.Num());
        int32 Missed = 0, Vertices = 0;
        double Most = 0.0;
        for (int32 L = 0; L < Render->LODResources.Num(); ++L)
        {
            const FStaticMeshLODResources& Lod = Render->LODResources[L];
            FStaticMeshComponentLODInfo& Info = Mesh->LODData[L];
            const int32 Count = Lod.GetNumVertices();
            TArray<FColor> Colors;
            Colors.Init(FColor(0, 0, 0, 255), Count);
            if (Info.OverrideVertexColors && static_cast<int32>(Info.OverrideVertexColors->GetNumVertices()) == Count)
            {
                for (int32 V = 0; V < Count; ++V)
                {
                    Colors[V] = Info.OverrideVertexColors->VertexColor(V);
                }
            }
            for (int32 V = 0; V < Count; ++V)
            {
                const FVector P = ToWorld.TransformPosition(FVector(Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(V)));
                const FVector N = NormalMatrix.TransformVector(FVector(FVector4(Lod.VertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(V)))).GetSafeNormal();
                bool bFound = false;
                const double Value = ValueAt(Grid, P, N, Precip.bSnow, bFound);
                Missed += bFound ? 0 : 1;
                Most = FMath::Max(Most, Value);
                (Precip.bSnow ? Colors[V].R : Colors[V].G) = Quantize(Precip.bSnow ? Value / FMath::Max(1e-6, DepthScaleCm) : Value);
            }
            Vertices += Count;
            if (Info.OverrideVertexColors)
            {
                Info.ReleaseOverrideVertexColorsAndBlock();
            }
            Info.OverrideVertexColors = new FColorVertexBuffer;
            Info.OverrideVertexColors->InitFromColorArray(Colors);
            Info.PaintedVertices.Empty();
            BeginInitResource(Info.OverrideVertexColors);
        }
#if WITH_EDITORONLY_DATA
        Mesh->bCustomOverrideVertexColorPerLOD = Render->LODResources.Num() > 1;
#endif
        Mesh->CachePaintedDataIfNecessary();
        Mesh->MarkRenderStateDirty();
        Mesh->MarkPackageDirty();
        ++Painted;
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("actor"), Mesh->GetOwner() ? Mesh->GetOwner()->GetActorLabel() : FString());
        Row->SetStringField(TEXT("component"), Mesh->GetName());
        Row->SetNumberField(TEXT("vertices"), Vertices);
        Row->SetNumberField(TEXT("verticesWithNoSite"), Missed);
        Row->SetNumberField(Precip.bSnow ? TEXT("maxSnowCm") : TEXT("maxWetness"), McpFindings::Round(Most, 1e-3));
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Painted;
}
} // namespace McpWeather
