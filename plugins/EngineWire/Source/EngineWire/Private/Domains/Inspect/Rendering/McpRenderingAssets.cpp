// Copyright (c) 2025 EngineWire Contributors
//
// audit_rendering's nanite, shader_complexity and permutations readers (McpRenderingAudit.h): the level's meshes and
// the materials under the root, as facts.

#include "Domains/Inspect/Rendering/McpRenderingAudit.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/StaticMeshComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "StaticParameterSet.h"

namespace McpRenderingAudit
{
namespace
{
FString StaticKey(UMaterialInstance* Instance)
{
    FStaticParameterSet Set;
#if MCP_HAS_GET_STATIC_PARAMETER_VALUES
    Instance->GetStaticParameterValues(Set);
#else
    Set = Instance->GetStaticParameters();
#endif
#if MCP_STATIC_SWITCHES_IN_EDITOR_ONLY_DATA
    const TArray<FStaticSwitchParameter>& Switches = Set.EditorOnly.StaticSwitchParameters;
#else
    const TArray<FStaticSwitchParameter>& Switches = Set.StaticSwitchParameters;
#endif
    TArray<FString> Parts;
    for (const FStaticSwitchParameter& Switch : Switches)
    {
        Parts.Add(FString::Printf(TEXT("%s=%d"), *Switch.ParameterInfo.Name.ToString(), Switch.Value ? 1 : 0));
    }
    Parts.Sort();
    return FString::Join(Parts, TEXT(","));
}

int32 UsageFlags(const UMaterial* Material)
{
    int32 Count = 0;
    for (TFieldIterator<FBoolProperty> It(UMaterial::StaticClass()); It; ++It)
    {
        Count += It->GetName().StartsWith(TEXT("bUsedWith")) && It->GetPropertyValue_InContainer(Material) ? 1 : 0;
    }
    return Count;
}
} // namespace

void ReadNanite(UWorld* World, int64 CandidateTriangles, FRead& Read, const TSharedPtr<FJsonObject>& Facts)
{
    if (!World)
    {
        return;
    }
    using McpDatalog::FValue;
    const auto N = [](int64 V) { return FValue::Number(V); };
    Read.Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("candidate_triangles")), N(CandidateTriangles)});
    TMap<const UStaticMesh*, int32> Seen; // each mesh's row: its triangles count once, its materials at every use
    int32 Nanite = 0, Plain = 0;
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        TInlineComponentArray<UStaticMeshComponent*> Components(*It);
        for (UStaticMeshComponent* Component : Components)
        {
            const UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr;
            if (!Mesh)
            {
                continue;
            }
            const bool bNanite = MCP_STATIC_MESH_NANITE_ENABLED(Mesh);
            const int32* Known = Seen.Find(Mesh);
            const int32 M = Known ? *Known : Seen.Add(Mesh, Read.Meshes.Add(Mesh->GetPathName()));
            if (!Known)
            {
                Read.Triangles.Add(bNanite ? 0 : Mesh->GetNumTriangles(0));
                Read.Facts.Add(TEXT("mesh"), {N(M), FValue::Bool(bNanite), N(Read.Triangles[M])});
                ++(bNanite ? Nanite : Plain);
            }
            if (!bNanite)
            {
                continue;
            }
            for (int32 Slot = 0; Slot < Component->GetNumMaterials(); ++Slot)
            {
                const UMaterialInterface* Material = Component->GetMaterial(Slot);
                const UMaterial* Base = Material ? Material->GetMaterial() : nullptr;
                if (!Base)
                {
                    continue;
                }
                const EBlendMode Blend = Material->GetBlendMode();
                const TCHAR* Kind = Blend == BLEND_Opaque ? TEXT("opaque") : Blend == BLEND_Masked ? TEXT("masked") : TEXT("translucent");
                const bool bMoved = MCP_GET_MATERIAL_INPUT(Base, WorldPositionOffset).IsConnected();
                Read.Facts.Add(TEXT("slot"), {N(M), N(Slot), FValue::Symbol(Kind), FValue::Bool(bMoved)});
                const TPair<int32, int32> At(M, Slot);
                if (Blend != BLEND_Opaque && Blend != BLEND_Masked)
                {
                    Read.UndrawnMaterial.FindOrAdd(At, Material->GetName());
                }
                else if ((Blend == BLEND_Masked || bMoved) && !Read.SlowMaterial.Contains(At))
                {
                    Read.SlowMaterial.Add(At, Material->GetName());
                    if (Blend == BLEND_Masked) Read.MaskedSlots.Add(At);
                }
            }
        }
    }
    Facts->SetNumberField(TEXT("naniteMeshes"), Nanite);
    Facts->SetNumberField(TEXT("otherMeshes"), Plain);
}

void ReadShaders(const FString& Root, int32 Offset, int32 Limit, bool bComplexity, bool bPermutations, FRead& Read, const TSharedPtr<FJsonObject>& Facts)
{
    using McpDatalog::FValue;
    const auto N = [](int64 V) { return FValue::Number(V); };
    Read.Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("max_instructions")), N(Read.MaxInstructions)});
    Read.Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("max_permutations")), N(Read.MaxPermutations)});
    FARFilter Filter;
    Filter.PackagePaths.Add(FName(*Root));
    Filter.bRecursivePaths = true;
    Filter.bRecursiveClasses = true;
    MCP_AR_FILTER_ADD_CLASS(Filter, UMaterialInterface::StaticClass());
    TArray<FAssetData> Assets;
    // Only the materials the caller may see (the path is /Game when omitted), so materialsTotal counts nothing else.
    McpHandlerUtils::GetHeldAssets(FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get(), Filter, Assets);
    // The registry lists loaded assets first, so the order would change once a first audit loaded them: by path instead.
    Assets.Sort([](const FAssetData& A, const FAssetData& B) { return A.PackageName.LexicalLess(B.PackageName); });
    int32 Measured = 0, NotCompiled = 0, Heaviest = 0;
    TMap<UMaterial*, int32> Parents;
    // A page of them, so a project of thousands is measured over several calls and the reply says which part this was.
    const int32 First = FMath::Clamp(Offset, 0, Assets.Num());
    const int32 End = FMath::Min(Assets.Num(), First + FMath::Clamp(Limit, 1, MaxMaterialLimit));
    Facts->SetNumberField(TEXT("materialsTotal"), Assets.Num());
    Facts->SetNumberField(TEXT("materialsOffset"), First);
    Facts->SetNumberField(TEXT("materialsConsidered"), End - First);
    Facts->SetBoolField(TEXT("materialsTruncated"), End < Assets.Num());
    for (int32 Index = First; Index < End; ++Index)
    {
        UMaterialInterface* Material = Cast<UMaterialInterface>(Assets[Index].GetAsset());
        if (!Material)
        {
            continue;
        }
        if (bComplexity)
        {
            const FMaterialStatistics Stats = UMaterialEditingLibrary::GetStatistics(Material);
            const bool bMeasured = Stats.NumPixelShaderInstructions > 0 || Stats.NumVertexShaderInstructions > 0; // else no shader map yet (or a null RHI)
            Measured += bMeasured ? 1 : 0;
            NotCompiled += bMeasured ? 0 : 1;
            Heaviest = bMeasured ? FMath::Max(Heaviest, Stats.NumPixelShaderInstructions) : Heaviest;
            const int32 I = Read.Materials.Add(Material->GetPathName());
            Read.MaterialStats.Add(FIntVector(Stats.NumPixelShaderInstructions, Stats.NumVertexShaderInstructions, Stats.NumSamplers));
            Read.Facts.Add(TEXT("material"), {N(I), N(Stats.NumPixelShaderInstructions), N(Stats.NumVertexShaderInstructions)});
        }
        UMaterialInstance* Instance = Cast<UMaterialInstance>(Material);
        if (bPermutations && Instance && Instance->GetMaterial())
        {
            UMaterial* Parent = Instance->GetMaterial();
            const int32* Known = Parents.Find(Parent);
            const int32 J = Known ? *Known : Parents.Add(Parent, Read.Parents.Add(Parent->GetPathName()));
            if (!Known)
            {
                Read.ParentFlags.Add(FMath::Max(UsageFlags(Parent), 1));
                Read.Facts.Add(TEXT("parent"), {N(J), N(Read.ParentFlags[J])});
            }
            Read.Facts.Add(TEXT("instance_key"), {N(J), FValue::Symbol(StaticKey(Instance))});
        }
    }
    if (bComplexity)
    {
        Facts->SetNumberField(TEXT("materialsMeasured"), Measured);
        Facts->SetNumberField(TEXT("materialsNotCompiled"), NotCompiled);
        Facts->SetNumberField(TEXT("heaviestPixelInstructions"), Heaviest);
    }
    if (bPermutations)
    {
        Facts->SetArrayField(TEXT("parents"), {});
    }
}
} // namespace McpRenderingAudit
