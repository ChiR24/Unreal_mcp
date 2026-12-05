// Copyright (c) 2025 EngineWire Contributors
//
// audit_budgets' memory, draw call and rendering feature checks (T060, T008; McpPerfBudgets.h): the memory the loaded
// level's meshes and sounds take (each asset once, its estimated total resource size, as the memreport counts it), the
// level's assets together with its textures, an estimate of the mesh draw calls, and whether the project renders with
// Lumen or virtual shadow maps where a platform's budgets say it may not.

#include "Domains/Performance/Manifest/McpPerfBudgetLevel.h"
#include "Domains/Performance/Manifest/McpPerfBudgets.h"

#include "Components/AudioComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Foundation/Budget/McpBudgetManifest.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "HAL/IConsoleManager.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Sound/SoundBase.h"

namespace McpPerfBudgets
{
namespace
{
constexpr double MemoryBytesPerMB = 1024.0 * 1024.0;

// Each asset once with its size, largest first, as offender rows.
TArray<TSharedPtr<FJsonValue>> SizeRows(const TMap<const UObject*, int64>& Sizes, int64& OutTotal)
{
    TArray<TPair<const UObject*, int64>> Sorted;  // TMap::Array() is missing from UE 5.0
    Sorted.Reserve(Sizes.Num());
    for (const TPair<const UObject*, int64>& Pair : Sizes) Sorted.Add(Pair);
    Sorted.Sort([](const TPair<const UObject*, int64>& L, const TPair<const UObject*, int64>& R) { return L.Value > R.Value; });
    TArray<TSharedPtr<FJsonValue>> Rows;
    OutTotal = 0;
    for (const TPair<const UObject*, int64>& Entry : Sorted)
    {
        OutTotal += Entry.Value;
        TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
        Json->SetStringField(TEXT("asset"), Entry.Key->GetPathName());
        Json->SetNumberField(TEXT("sizeMB"), McpRoundTo(Entry.Value / MemoryBytesPerMB, 100.0));
        Rows.Add(MakeShared<FJsonValueObject>(Json));
    }
    return Rows;
}

TSharedPtr<FJsonObject> MemoryRow(const TCHAR* Check, const TCHAR* Field, const TCHAR* What, const TMap<const UObject*, int64>& Sizes,
                                  const McpBudgetManifest::FResolved& Budgets, double& OutMB,
                                  FBudgetRead& Read)
{
    TSharedPtr<FJsonObject> Row = AuditRow(Check, Field, TEXT("MB"), Budgets);
    int64 Total = 0;
    SetRows(Row, TEXT("largest"), SizeRows(Sizes, Total));
    Row->SetNumberField(TEXT("assets"), Sizes.Num());
    Row->SetStringField(TEXT("measuredAs"), FString::Printf(TEXT("the estimated total resource size of the %s the loaded level uses, each once"), What));
    OutMB = Total / MemoryBytesPerMB;
    Judge(Read, Row, OutMB);
    return Row;
}

int32 CVarInt(const TCHAR* Name)
{
    const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
    return Variable ? Variable->GetInt() : 0;
}

TSharedPtr<FJsonObject> FeatureRow(FBudgetRead& Read, const TCHAR* Check, const TCHAR* Field, bool bUsed, const FString& How,
                                   const McpBudgetManifest::FResolved& Budgets)
{
    TSharedPtr<FJsonObject> Row = AuditRow(Check, Field, TEXT("on"), Budgets);
    Row->SetBoolField(TEXT("measured"), bUsed);
    Row->SetStringField(TEXT("measuredAs"), How);
    if (const McpBudgetManifest::FValue* Allowed = Budgets.Find(Field))
    {
        Row->SetBoolField(TEXT("limit"), Allowed->Value != 0.0);
        Read.Fact(Row, TEXT("allowed"), Allowed->Value != 0.0 ? 1 : 0);
        Read.Fact(Row, TEXT("used"), bUsed ? 1 : 0);
    }
    return Row;
}
} // namespace

void AuditMemory(FBudgetRead& Read, UWorld* World, const McpBudgetManifest::FResolved& Budgets, double TextureMB, TSharedPtr<FJsonObject>* OutMesh,
                 TSharedPtr<FJsonObject>* OutAudio, TSharedPtr<FJsonObject>* OutAsset)
{
    TMap<const UObject*, int64> Meshes;
    TMap<const UObject*, int64> Sounds;
    const auto Count = [](TMap<const UObject*, int64>& Into, UObject* Asset) {
        if (Asset && !Into.Contains(Asset))
        {
            Into.Add(Asset, Asset->GetResourceSizeBytes(EResourceSizeMode::EstimatedTotal));
        }
    };
    ForEachComponent<UStaticMeshComponent>(World, [&](const AActor*, UStaticMeshComponent* Component) { Count(Meshes, Component->GetStaticMesh()); });
    ForEachComponent<USkeletalMeshComponent>(World, [&](const AActor*, USkeletalMeshComponent* Component) { Count(Meshes, MCP_SKELETAL_MESH_ASSET(Component)); });
    ForEachComponent<UAudioComponent>(World, [&](const AActor*, UAudioComponent* Component) { Count(Sounds, Component->Sound); });
    double MeshMB = 0.0, AudioMB = 0.0;
    const TSharedPtr<FJsonObject> Mesh = MemoryRow(TEXT("mesh_memory"), TEXT("meshMemoryMB"), TEXT("static and skeletal meshes"), Meshes, Budgets, MeshMB, Read);
    const TSharedPtr<FJsonObject> Audio = MemoryRow(TEXT("audio_memory"), TEXT("audioMemoryMB"), TEXT("sounds on audio components"), Sounds, Budgets, AudioMB, Read);
    if (OutMesh)
    {
        *OutMesh = Mesh;
    }
    if (OutAudio)
    {
        *OutAudio = Audio;
    }
    if (OutAsset)
    {
        TSharedPtr<FJsonObject> Row = AuditRow(TEXT("asset_memory"), TEXT("assetMemoryMB"), TEXT("MB"), Budgets);
        const bool bTextures = TextureMB >= 0.0;
        Row->SetNumberField(TEXT("textureMB"), McpRoundTo(FMath::Max(TextureMB, 0.0), 100.0));
        Row->SetNumberField(TEXT("meshMB"), McpRoundTo(MeshMB, 100.0));
        Row->SetNumberField(TEXT("audioMB"), McpRoundTo(AudioMB, 100.0));
        Row->SetBoolField(TEXT("texturesCounted"), bTextures);
        Row->SetStringField(TEXT("measuredAs"), bTextures ? TEXT("the loaded level's textures (every mip), meshes and sounds together")
            : TEXT("the loaded level's meshes and sounds only: no texture is built, so texture memory could not be counted"));
        Judge(Read, Row, FMath::Max(TextureMB, 0.0) + MeshMB + AudioMB);
        *OutAsset = Row;
    }
}

TSharedPtr<FJsonObject> AuditDrawCalls(FBudgetRead& Read, UWorld* World, const McpBudgetManifest::FResolved& Budgets)
{
    // Before culling and dynamic instancing: one draw per mesh section of each component (an instanced component draws
    // each section once for all its instances), and Nanite one per material it rasterizes, however many meshes use it.
    int64 Draws = 0;
    TSet<const UObject*> NaniteMaterials;
    ForEachComponent<UStaticMeshComponent>(World, [&](const AActor*, UStaticMeshComponent* Component) {
        const UStaticMesh* Mesh = Component->GetStaticMesh();
        if (!Mesh || !Component->IsVisible() || !Mesh->GetRenderData() || Mesh->GetRenderData()->LODResources.Num() == 0)
        {
            return;
        }
        if (MCP_STATIC_MESH_NANITE_ENABLED(Mesh))
        {
            for (int32 Slot = 0; Slot < Component->GetNumMaterials(); ++Slot)
            {
                NaniteMaterials.Add(Component->GetMaterial(Slot));
            }
            return;
        }
        Draws += Mesh->GetRenderData()->LODResources[0].Sections.Num();
    });
    ForEachComponent<USkeletalMeshComponent>(World, [&](const AActor*, USkeletalMeshComponent* Component) {
        USkeletalMesh* Mesh = MCP_SKELETAL_MESH_ASSET(Component);
        const FSkeletalMeshRenderData* Render = Mesh && Component->IsVisible() ? Mesh->GetResourceForRendering() : nullptr;
        Draws += Render && Render->LODRenderData.Num() > 0 ? Render->LODRenderData[0].RenderSections.Num() : 0;
    });
    TSharedPtr<FJsonObject> Row = AuditRow(TEXT("draw_calls"), TEXT("maxDrawCalls"), TEXT("draws"), Budgets);
    Row->SetNumberField(TEXT("meshDraws"), double(Draws));
    Row->SetNumberField(TEXT("naniteMaterials"), NaniteMaterials.Num());
    Row->SetStringField(TEXT("measuredAs"), TEXT("mesh sections drawn at the first LOD before culling, plus one per Nanite material"));
    Judge(Read, Row, double(Draws + NaniteMaterials.Num()));
    return Row;
}

void AuditRenderFeatures(FBudgetRead& Read, const McpBudgetManifest::FResolved& Budgets, TSharedPtr<FJsonObject>* OutLumen, TSharedPtr<FJsonObject>* OutVsm)
{
    if (OutLumen)
    {
        const bool bGi = CVarInt(TEXT("r.DynamicGlobalIlluminationMethod")) == 1;
        const bool bReflections = CVarInt(TEXT("r.ReflectionMethod")) == 1;
        *OutLumen = FeatureRow(Read, TEXT("lumen"), TEXT("allowLumen"), bGi || bReflections,
                               FString::Printf(TEXT("Lumen global illumination %s, Lumen reflections %s (r.DynamicGlobalIlluminationMethod, r.ReflectionMethod)"),
                                               bGi ? TEXT("on") : TEXT("off"), bReflections ? TEXT("on") : TEXT("off")), Budgets);
    }
    if (OutVsm)
    {
        *OutVsm = FeatureRow(Read, TEXT("virtual_shadow_maps"), TEXT("allowVirtualShadowMaps"), CVarInt(TEXT("r.Shadow.Virtual.Enable")) != 0,
                             TEXT("r.Shadow.Virtual.Enable"), Budgets);
    }
}
} // namespace McpPerfBudgets
