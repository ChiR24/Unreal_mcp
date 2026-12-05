// Copyright (c) 2025 EngineWire Contributors
//
// audit_ship_readiness' content (McpShipReadiness.h): what the loaded level draws, each asset once. A texture's side
// is the longest side it cooks to for a platform: its source held to its own maximum texture size, then halved for each
// mip the cooker strips, which the platform's device profile's texture LOD settings decide from the texture's LOD group
// (its group's LOD bias and size caps, the texture's own bias, its minimum size and mip settings): mobile cooks with
// the Android profile, and WebGPU, which has no platform of its own, with the engine's GlobalDefaults. A material counts the textures its expressions sample
// with those its instance parameters put in their place. A static mesh's buffer is the largest of its first LOD's
// position, tangent, texture coordinate and index buffers, in bytes.

#include "Domains/Performance/ShipReadiness/McpShipReadiness.h"

#include "Components/StaticMeshComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "DeviceProfiles/DeviceProfile.h"
#include "DeviceProfiles/DeviceProfileManager.h"
#include "Domains/Performance/Manifest/McpPerfBudgetLevel.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/TextureLODSettings.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "StaticMeshResources.h"

namespace McpShipReadiness
{
namespace
{
// The mips the cooker strips for a platform: UTextureLODSettings::CalculateLODBias as the cook calls it, with the
// texture's minimum size and streamability on the engines whose settings take them.
// The texture is a template parameter too, so the engines without GetMinTextureSize drop this overload instead of failing.
template <typename TSettings, typename TTexture>
auto StrippedMips(const TSettings& Settings, const TTexture& Texture, int32 Width, int32 Height, int)
    -> decltype(Settings.CalculateLODBias(Width, Height, Texture.GetMinTextureSize(), Texture.GetMaxTextureSize(), 0, 0, 0, Texture.MipGenSettings, false, Texture.IsStreamable()))
{
    return Settings.CalculateLODBias(Width, Height, Texture.GetMinTextureSize(), Texture.GetMaxTextureSize(), Texture.LODGroup, Texture.LODBias, 0,
                                     Texture.MipGenSettings, Texture.VirtualTextureStreaming != 0, Texture.IsStreamable());
}

template <typename TSettings, typename TTexture>
int32 StrippedMips(const TSettings& Settings, const TTexture& Texture, int32 Width, int32 Height, long)
{
    return Settings.CalculateLODBias(Width, Height, MCP_TEXTURE_MAX_SIZE(Texture), Texture.LODGroup, Texture.LODBias, 0, Texture.MipGenSettings,
                                     Texture.VirtualTextureStreaming != 0);
}

const UTextureLODSettings* ProfileSettings(const TCHAR* Profile)
{
    const UDeviceProfile* Found = UDeviceProfileManager::Get().FindProfile(Profile, false);
    return Found ? Found->GetTextureLODSettings() : nullptr;
}

int64 LargestBuffer(const UStaticMesh& Mesh)
{
    const FStaticMeshRenderData* Render = Mesh.GetRenderData();
    if (!Render || Render->LODResources.Num() == 0)
    {
        return 0;
    }
    const FStaticMeshLODResources& Lod = Render->LODResources[0];
    const int64 Positions = int64(Lod.VertexBuffers.PositionVertexBuffer.GetNumVertices()) * Lod.VertexBuffers.PositionVertexBuffer.GetStride();
    // The size getters are const only from 5.3; they read the buffer and change nothing.
    FStaticMeshVertexBuffer& Vertices = const_cast<FStaticMeshVertexBuffer&>(Lod.VertexBuffers.StaticMeshVertexBuffer);
    const int64 Tangents = Vertices.GetTangentSize();
    const int64 Coordinates = Vertices.GetTexCoordSize();
    const int64 Indices = int64(Lod.IndexBuffer.GetNumIndices()) * (Lod.IndexBuffer.Is32Bit() ? 4 : 2);
    return FMath::Max(FMath::Max(Positions, Tangents), FMath::Max(Coordinates, Indices));
}
} // namespace

const UTextureLODSettings* EngineTextureSettings()
{
    const UTextureLODSettings* Global = ProfileSettings(TEXT("GlobalDefaults"));
    return Global ? Global : GetDefault<UTextureLODSettings>();
}

int32 CookedSide(const UTexture& Texture, const UTextureLODSettings* Settings)
{
#if WITH_EDITORONLY_DATA
    int32 Width = Texture.Source.GetSizeX();
    int32 Height = Texture.Source.GetSizeY();
    if (Width <= 0 || Height <= 0)
    {
        Width = int32(Texture.GetSurfaceWidth());
        Height = int32(Texture.GetSurfaceHeight());
    }
    const int32 Max = MCP_TEXTURE_MAX_SIZE(Texture);
    int32 Side = FMath::Max(Max > 0 ? FMath::Min(Width, Max) : Width, Max > 0 ? FMath::Min(Height, Max) : Height);
    if (Settings && Texture.LODGroup < Settings->TextureLODGroups.Num() && Width > 0 && Height > 0)
    {
        Side = FMath::Max(1, Side >> FMath::Max(0, StrippedMips(*Settings, Texture, Width, Height, 0)));
    }
    return Side;
#else
    return FMath::Max(int32(Texture.GetSurfaceWidth()), int32(Texture.GetSurfaceHeight()));
#endif
}

void ReadContent(UWorld* World, FShipRead& Read)
{
    TSet<const UTexture*> SeenTextures;
    TSet<const UMaterialInterface*> SeenMaterials;
    TSet<const UStaticMesh*> SeenMeshes;
    const TPair<const TCHAR*, const UTextureLODSettings*> Cooks[] = {{TEXT("mobile"), ProfileSettings(TEXT("Android"))}, {TEXT("webgpu"), EngineTextureSettings()}};
    McpPerfBudgets::ForEachComponent<UPrimitiveComponent>(World, [&](const AActor*, UPrimitiveComponent* Component) {
        TArray<UMaterialInterface*> Used;
        Component->GetUsedMaterials(Used);
        for (const UMaterialInterface* Material : Used)
        {
            if (!Material || SeenMaterials.Contains(Material))
            {
                continue;
            }
            SeenMaterials.Add(Material);
            TSet<const UTexture*> Textures;
            Material->GetReferencedTexturesAndOverrides(Textures);
            Textures.Remove(nullptr);
            Read.Facts.Add(TEXT("material"), {McpDatalog::FValue::Number(Read.Materials.Num()), McpDatalog::FValue::Number(Textures.Num())});
            Read.Materials.Add(Material->GetPathName());
            Read.MaterialTextures.Add(Textures.Num());
            for (const UTexture* Texture : Textures)
            {
                if (!SeenTextures.Contains(Texture))
                {
                    SeenTextures.Add(Texture);
                    for (const TPair<const TCHAR*, const UTextureLODSettings*>& Cook : Cooks)
                    {
                        const int32 Side = CookedSide(*Texture, Cook.Value);
                        Read.Facts.Add(TEXT("texture"), {McpDatalog::FValue::Number(Read.Textures.Num()), McpDatalog::FValue::Symbol(Cook.Key), McpDatalog::FValue::Number(Side)});
                        Read.TextureSides.FindOrAdd(Cook.Key).Add(Side);
                    }
                    Read.Textures.Add(Texture->GetPathName());
                }
            }
        }
        const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Component);
        const UStaticMesh* Mesh = Static ? Static->GetStaticMesh() : nullptr;
        if (Mesh && !SeenMeshes.Contains(Mesh))
        {
            SeenMeshes.Add(Mesh);
            const int32 K = Read.Meshes.Num();
            const int64 Bytes = LargestBuffer(*Mesh);
            Read.Facts.Add(TEXT("buffer"), {McpDatalog::FValue::Number(K), McpDatalog::FValue::Number(Bytes)});
            if (MCP_STATIC_MESH_NANITE_ENABLED(Mesh))
            {
                Read.Facts.Add(TEXT("nanite"), {McpDatalog::FValue::Number(K)});
            }
            Read.Meshes.Add(Mesh->GetPathName());
            Read.MeshBytes.Add(Bytes);
        }
    });
}
} // namespace McpShipReadiness
