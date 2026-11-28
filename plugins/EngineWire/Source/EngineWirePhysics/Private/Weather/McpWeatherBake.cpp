// Copyright (c) 2025 EngineWire Contributors
//
// Weather maps (McpWeather.h): each mesh's sites baked into a texture over its unique UVs (its lightmap channel), so the
// snow line is as sharp as the sites are, whatever the mesh's tessellation (a cube's floor has four vertices). Each
// texel inside a UV triangle takes the world point under it and the weighted value of its own component's sites near
// it that face its way (inverse square distance: the nearest site rules, its neighbours smooth); texels outside every
// triangle are filled from their neighbours so filtering at chart edges reads no black.

#include "Weather/McpWeather.h"

#include "Components/StaticMeshComponent.h"
#include "Domains/Texture/McpTextureShared.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "GameFramework/Actor.h"
#include "StaticMeshResources.h"

namespace McpWeather
{
namespace
{
double WeatherAt(const FGrid& Grid, const FVector& P, const FVector& N, bool bSnow, bool& bFound)
{
    double Sum = 0.0, Weight = 0.0;
    Grid.Near(P, [&](int32 I) {
        const FSite& S = Grid.Sites[I];
        const double Alike = FVector::DotProduct(S.Normal, N);
        if (Alike > 0.5)
        {
            const double W = Alike / (FVector::DistSquared(S.Pos, P) + 0.0625 * S.Area);
            Sum += W * (bSnow ? S.SnowCm : S.Wetness);
            Weight += W;
        }
    });
    bFound = Weight > 0.0;
    return bFound ? Sum / Weight : 0.0;
}

FString AssetSafe(const FString& In)
{
    FString Out;
    for (const TCHAR C : In)
    {
        Out.AppendChar(FChar::IsAlnum(C) ? C : TEXT('_'));
    }
    return Out;
}

uint8 Byte(double Value) { return static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Value * 255.0), 0, 255)); }
} // namespace

bool Bake(const FField& Field, const FPrecip& Precip, double DepthScaleCm, const FString& Folder, TArray<FBaked>& Out, FString& Why)
{
    // a texel about a third of the base site, so the refined sites near a shadow's edge still show
    const double TexelCm = FMath::Max(1.0, Field.Spacing / 3.0);
    for (int32 C = 0; C < Field.Components.Num(); ++C)
    {
        UStaticMeshComponent* Mesh = Field.Components[C];
        UStaticMesh* Static = Mesh->GetStaticMesh();
        const FStaticMeshRenderData* Render = Static ? Static->GetRenderData() : nullptr;
        if (!Render || Render->LODResources.Num() == 0)
        {
            continue;
        }
        const FStaticMeshLODResources& Lod = Render->LODResources[0];
        FBaked B;
        B.Mesh = Mesh;
        B.bSnow = Precip.bSnow;
        const int32 Light = Static->GetLightMapCoordinateIndex();
        B.Channel = Light > 0 && Light < static_cast<int32>(Lod.GetNumTexCoords()) ? Light : 0;
        const FTransform& ToWorld = Mesh->GetComponentTransform();
        const FMatrix NormalMatrix = ToWorld.ToMatrixWithScale().Inverse().GetTransposed();
        const FIndexArrayView Indices = Lod.IndexBuffer.GetArrayView();
        double Area = 0.0;
        for (int32 I = 0; I + 2 < Indices.Num(); I += 3)
        {
            const FVector A = ToWorld.TransformPosition(FVector(Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(Indices[I])));
            Area += 0.5 * FVector::CrossProduct(ToWorld.TransformPosition(FVector(Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(Indices[I + 1]))) - A,
                                                ToWorld.TransformPosition(FVector(Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(Indices[I + 2]))) - A).Size();
        }
        // UV charts fill about half the square: twice the area's texels, to a power of two
        B.Size = FMath::Clamp(static_cast<int32>(FMath::RoundUpToPowerOfTwo(static_cast<uint32>(FMath::CeilToInt(FMath::Sqrt(2.0 * Area) / TexelCm)))), 32, 1024);
        const int32 N = B.Size;
        TArray<double> Value;
        TArray<bool> Written;
        Value.SetNumZeroed(N * N);
        Written.SetNumZeroed(N * N);
        const FGrid Grid(Field.Sites, FMath::Max(1.0, Field.Spacing), C);
        for (int32 I = 0; I + 2 < Indices.Num(); I += 3)
        {
            FVector P[3], Nrm = FVector::ZeroVector;
            FVector2D T[3];
            for (int32 K = 0; K < 3; ++K)
            {
                const uint32 V = Indices[I + K];
                P[K] = ToWorld.TransformPosition(FVector(Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(V)));
                const FVector2f UV = Lod.VertexBuffers.StaticMeshVertexBuffer.GetVertexUV(V, B.Channel);
                T[K] = FVector2D(UV.X * N, UV.Y * N);
                Nrm += NormalMatrix.TransformVector(FVector(FVector4(Lod.VertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(V))));
            }
            Nrm = Nrm.GetSafeNormal();
            const double Det = (T[1].X - T[0].X) * (T[2].Y - T[0].Y) - (T[2].X - T[0].X) * (T[1].Y - T[0].Y);
            if (FMath::Abs(Det) < 1e-12)
            {
                continue;
            }
            const int32 X0 = FMath::Max(0, FMath::FloorToInt(FMath::Min3(T[0].X, T[1].X, T[2].X))), X1 = FMath::Min(N - 1, FMath::CeilToInt(FMath::Max3(T[0].X, T[1].X, T[2].X)));
            const int32 Y0 = FMath::Max(0, FMath::FloorToInt(FMath::Min3(T[0].Y, T[1].Y, T[2].Y))), Y1 = FMath::Min(N - 1, FMath::CeilToInt(FMath::Max3(T[0].Y, T[1].Y, T[2].Y)));
            for (int32 Y = Y0; Y <= Y1; ++Y)
            {
                for (int32 X = X0; X <= X1; ++X)
                {
                    // the texel's centre in the triangle's barycentric coordinates, a little outside counted in
                    const FVector2D Q(X + 0.5, Y + 0.5);
                    const double W1 = ((Q.X - T[0].X) * (T[2].Y - T[0].Y) - (T[2].X - T[0].X) * (Q.Y - T[0].Y)) / Det;
                    const double W2 = ((T[1].X - T[0].X) * (Q.Y - T[0].Y) - (Q.X - T[0].X) * (T[1].Y - T[0].Y)) / Det;
                    const double W0 = 1.0 - W1 - W2;
                    if (W0 < -1e-6 || W1 < -1e-6 || W2 < -1e-6)
                    {
                        continue;
                    }
                    bool bFound = false;
                    const double V = WeatherAt(Grid, P[0] * W0 + P[1] * W1 + P[2] * W2, Nrm, Precip.bSnow, bFound);
                    Value[Y * N + X] = V, Written[Y * N + X] = true;
                    B.Most = FMath::Max(B.Most, V);
                }
            }
        }
        // fill the texels outside every chart from their written neighbours, a few rings out
        for (int32 Ring = 0; Ring < 4; ++Ring)
        {
            TArray<bool> Was = Written;
            for (int32 Y = 0; Y < N; ++Y)
                for (int32 X = 0; X < N; ++X)
                {
                    if (Was[Y * N + X])
                    {
                        continue;
                    }
                    double Sum = 0.0;
                    int32 Count = 0;
                    for (const FIntPoint D : {FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1)})
                    {
                        const int32 Xn = X + D.X, Yn = Y + D.Y;
                        if (Xn >= 0 && Yn >= 0 && Xn < N && Yn < N && Was[Yn * N + Xn])
                        {
                            Sum += Value[Yn * N + Xn], ++Count;
                        }
                    }
                    if (Count > 0)
                    {
                        Value[Y * N + X] = Sum / Count, Written[Y * N + X] = true;
                    }
                }
        }
        const FString Name = FString::Printf(TEXT("T_Weather_%s_%s"), *AssetSafe(Mesh->GetOwner() ? Mesh->GetOwner()->GetActorLabel() : FString()), *AssetSafe(Mesh->GetName()));
        // the other channel kept from the map this mesh already has (snow and wetness are baked by separate calls)
        TArray<uint8> Pixels;
        Pixels.Init(0, N * N * 4);
        UTexture2D* Existing = LoadObject<UTexture2D>(nullptr, *(Folder / Name + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
        TArray64<uint8> Old;
        const bool bKeep = Existing && Existing->Source.IsValid() && Existing->Source.GetSizeX() == N && Existing->Source.GetSizeY() == N
            && Existing->Source.GetFormat() == TSF_BGRA8 && Existing->Source.GetMipData(Old, 0) && Old.Num() == Pixels.Num();
        for (int32 I = 0; I < N * N; ++I)
        {
            // BGRA: R at 2, G at 1
            Pixels[I * 4 + 3] = 255;
            Pixels[I * 4 + 2] = Precip.bSnow ? Byte(Value[I] / FMath::Max(1e-6, DepthScaleCm)) : bKeep ? Old[I * 4 + 2] : 0;
            Pixels[I * 4 + 1] = Precip.bSnow ? (bKeep ? Old[I * 4 + 1] : 0) : Byte(Value[I]);
        }
        B.Map = McpTextureHandlers::CreateEmptyTexture(Folder, Name, N, N, false);
        if (!B.Map)
        {
            Why = FString::Printf(TEXT("the weather map %s/%s could not be made"), *Folder, *Name);
            return false;
        }
        // data, not colour: linear, uncompressed, filtered within the chart and clamped at its border
        B.Map->SRGB = false;
        B.Map->CompressionSettings = TC_VectorDisplacementmap;
        B.Map->MipGenSettings = TMGS_NoMipmaps;
        B.Map->AddressX = TA_Clamp, B.Map->AddressY = TA_Clamp;
        if (!McpTextureHandlers::UpdateTextureBGRA8(B.Map, N, N, Pixels) || !McpTextureHandlers::SaveTextureAsset(B.Map))
        {
            Why = FString::Printf(TEXT("the weather map %s could not be written or saved"), *B.Map->GetPathName());
            return false;
        }
        Out.Add(B);
    }
    return true;
}
} // namespace McpWeather
