#include "Domains/Skeleton/Assets/McpSkeletonAssetLoading.h"
#include "Domains/Skeleton/Assets/McpSkeletonPayload.h"

#include "Engine/SkeletalMesh.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Safety/McpSafeOperations.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "ClothingAssetBase.h"
#include "ClothingAsset.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"

namespace
{
struct FClothBindOutcome
{
    bool bSuccess = false;
    FString Message;
    FString ErrorCode;
    TSharedPtr<FJsonObject> Result;
};

TArray<TSharedPtr<FJsonValue>> DescribeClothAssets(USkeletalMesh* Mesh)
{
    TArray<TSharedPtr<FJsonValue>> ClothingArray;
    for (UClothingAssetBase* ClothAsset : Mesh->GetMeshClothingAssets())
    {
        if (!ClothAsset)
        {
            continue;
        }
        TSharedPtr<FJsonObject> ClothObj = McpHandlerUtils::CreateResultObject();
        ClothObj->SetStringField(TEXT("name"), ClothAsset->GetName());
        ClothObj->SetStringField(TEXT("path"), ClothAsset->GetPathName());
        if (const UClothingAssetCommon* CommonAsset = Cast<UClothingAssetCommon>(ClothAsset))
        {
            ClothObj->SetNumberField(TEXT("numLods"), CommonAsset->LodData.Num());
        }
        ClothingArray.Add(MakeShared<FJsonValueObject>(ClothObj));
    }
    return ClothingArray;
}

// Resolves the cloth asset a request names: by name (or path) among the
// mesh's clothing assets, else by object path. A path-loaded asset that is
// not yet registered on the mesh is added when bAllowAdd is set.
UClothingAssetBase* ResolveClothAsset(USkeletalMesh* Mesh, const FString& ClothAssetName, const FString& ClothAssetPath,
    bool bAllowAdd, FString& OutError, FString& OutErrorCode)
{
    if (!ClothAssetName.IsEmpty())
    {
        for (UClothingAssetBase* ClothAsset : Mesh->GetMeshClothingAssets())
        {
            if (ClothAsset && (ClothAsset->GetName() == ClothAssetName || ClothAsset->GetPathName() == ClothAssetName))
            {
                return ClothAsset;
            }
        }
    }

    if (!ClothAssetPath.IsEmpty())
    {
        const FString SanitizedPath = SanitizeProjectRelativePath(ClothAssetPath);
        if (SanitizedPath.IsEmpty())
        {
            OutError = McpPathRefusalMessage(TEXT("clothAssetPath"), ClothAssetPath);
            OutErrorCode = TEXT("INVALID_PATH");
            return nullptr;
        }
        UClothingAssetBase* Loaded = Cast<UClothingAssetBase>(StaticLoadObject(UClothingAssetBase::StaticClass(), nullptr, *SanitizedPath));
        if (!Loaded)
        {
            OutError = FString::Printf(TEXT("Cloth asset not found: %s"), *ClothAssetPath);
            OutErrorCode = TEXT("CLOTH_NOT_FOUND");
            return nullptr;
        }
        if (!Mesh->GetMeshClothingAssets().Contains(Loaded))
        {
            if (!bAllowAdd)
            {
                OutError = FString::Printf(TEXT("Cloth asset '%s' is not registered on %s; use assign_cloth_asset_to_mesh to add it"),
                    *Loaded->GetName(), *Mesh->GetPathName());
                OutErrorCode = TEXT("CLOTH_NOT_FOUND");
                return nullptr;
            }
            // AddClothingAsset skips, without a word, an asset the mesh does not own (its outer); binding it then fails.
            if (Loaded->GetOuter() != Mesh)
            {
                OutError = FString::Printf(TEXT("Cloth asset '%s' belongs to %s, and a clothing asset binds only to the mesh "
                    "that owns it; nothing was changed."), *Loaded->GetName(), *Loaded->GetOuter()->GetPathName());
                OutErrorCode = TEXT("CLOTH_NOT_OWNED");
                return nullptr;
            }
            // Added with the bind, in its undo step, once the LOD, section and asset LOD are checked.
        }
        return Loaded;
    }

    OutError = FString::Printf(TEXT("Cloth asset '%s' not found on %s"), *ClothAssetName, *Mesh->GetPathName());
    OutErrorCode = TEXT("CLOTH_NOT_FOUND");
    return nullptr;
}

FClothBindOutcome RunClothBinding(const TSharedPtr<FJsonObject>& Payload, bool bAllowAdd)
{
    FClothBindOutcome Outcome;
    const FString SkeletalMeshPath = GetJsonStringField(Payload, TEXT("skeletalMeshPath"));
    if (SkeletalMeshPath.IsEmpty())
    {
        Outcome.Message = TEXT("skeletalMeshPath is required");
        Outcome.ErrorCode = TEXT("MISSING_PARAMETER");
        return Outcome;
    }

    FString Error;
    USkeletalMesh* Mesh = McpSkeletonHandlers::LoadSkeletalMeshFromPathSkel(SkeletalMeshPath, Error);
    if (!Mesh)
    {
        Outcome.Message = Error;
        Outcome.ErrorCode = TEXT("MESH_NOT_FOUND");
        return Outcome;
    }

    const FString ClothAssetName = GetJsonStringField(Payload, TEXT("clothAssetName"));
    const FString ClothAssetPath = GetJsonStringField(Payload, TEXT("clothAssetPath"));
    const int32 MeshLodIndex = GetJsonIntField(Payload, TEXT("meshLodIndex"), GetJsonIntField(Payload, TEXT("lodIndex"), 0));
    const int32 SectionIndex = GetJsonIntField(Payload, TEXT("sectionIndex"), 0);
    const int32 AssetLodIndex = GetJsonIntField(Payload, TEXT("assetLodIndex"), 0);

    Outcome.Result = McpHandlerUtils::CreateResultObject();
    Outcome.Result->SetStringField(TEXT("skeletalMeshPath"), SkeletalMeshPath);
    Outcome.Result->SetArrayField(TEXT("availableClothAssets"), DescribeClothAssets(Mesh));

    if (ClothAssetName.IsEmpty() && ClothAssetPath.IsEmpty())
    {
        // Listing the candidates is not a binding; fail so the caller knows
        // nothing changed.
        Outcome.Message = FString::Printf(
            TEXT("No cloth asset specified; %s has %d clothing asset(s). Pass clothAssetName (see availableClothAssets) or clothAssetPath."),
            *Mesh->GetName(), Mesh->GetMeshClothingAssets().Num());
        Outcome.ErrorCode = TEXT("CLOTH_ASSET_REQUIRED");
        return Outcome;
    }

    UClothingAssetBase* ClothAsset = ResolveClothAsset(Mesh, ClothAssetName, ClothAssetPath, bAllowAdd, Outcome.Message, Outcome.ErrorCode);
    if (!ClothAsset)
    {
        return Outcome;
    }

    const auto RefuseBind = [&]()
    {
        Outcome.Message = FString::Printf(
            TEXT("Failed to bind cloth asset '%s' to %s LOD %d section %d (asset LOD %d); check that the LOD, section and asset LOD exist"),
            *ClothAsset->GetName(), *Mesh->GetName(), MeshLodIndex, SectionIndex, AssetLodIndex);
        Outcome.ErrorCode = TEXT("BIND_FAILED");
        return Outcome;
    };
    // The mesh LOD, its section and the cloth asset's LOD, checked before the undo step: a refused bind left the mesh
    // marked changed with nothing recorded.
    const FSkeletalMeshModel* Model = Mesh->GetImportedModel();
    const UClothingAssetCommon* ClothCommon = Cast<UClothingAssetCommon>(ClothAsset);
    if (!Model || !Model->LODModels.IsValidIndex(MeshLodIndex) || !Model->LODModels[MeshLodIndex].Sections.IsValidIndex(SectionIndex) ||
        (ClothCommon && !ClothCommon->LodData.IsValidIndex(AssetLodIndex)))
    {
        return RefuseBind();
    }
    {
        // One undo step for the bind, closed before the save.
        FMcpAssetEdit Edit(TEXT("Bind Cloth"), {Mesh}, Outcome.Result);
        const bool bAdd = !Mesh->GetMeshClothingAssets().Contains(ClothAsset);
        if (bAdd)
        {
            Mesh->AddClothingAsset(ClothAsset);  // assign_cloth_asset_to_mesh: ResolveClothAsset allowed it
        }
        if (!ClothAsset->BindToSkeletalMesh(Mesh, MeshLodIndex, SectionIndex, AssetLodIndex))
        {
            if (bAdd)
            {
                Mesh->GetMeshClothingAssets().Remove(ClothAsset);  // a refused bind leaves the mesh as it was
            }
            Edit.Transaction.Cancel();
            return RefuseBind();
        }
        Mesh->PostEditChange();
        Mesh->MarkPackageDirty();
    }

    Outcome.bSuccess = true;
    Outcome.Result->SetStringField(TEXT("clothAssetName"), ClothAsset->GetName());
    Outcome.Result->SetStringField(TEXT("clothAssetPath"), ClothAsset->GetPathName());
    Outcome.Result->SetNumberField(TEXT("meshLodIndex"), MeshLodIndex);
    Outcome.Result->SetNumberField(TEXT("sectionIndex"), SectionIndex);
    Outcome.Result->SetNumberField(TEXT("assetLodIndex"), AssetLodIndex);
    Outcome.Result->SetBoolField(TEXT("bound"), true);
    McpSkeletonHandlers::SaveAndReport(Mesh, Payload, Outcome.Result);
    Outcome.Message = FString::Printf(TEXT("Cloth asset '%s' bound to %s LOD %d section %d"),
        *ClothAsset->GetName(), *Mesh->GetName(), MeshLodIndex, SectionIndex);
    return Outcome;
}
} // namespace

bool UEngineWireSubsystem::HandleBindClothToSkeletalMesh(
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    const FClothBindOutcome Outcome = RunClothBinding(Payload, /*bAllowAdd*/ false);
    SendAutomationResponse(RequestingSocket, RequestId, Outcome.bSuccess, Outcome.Message, Outcome.Result, Outcome.ErrorCode);
    return true;
}

bool UEngineWireSubsystem::HandleAssignClothAssetToMesh(
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    // Same binding as bind_cloth_to_skeletal_mesh, but a clothAssetPath that
    // is not yet on the mesh is registered first (UClothingAssetBase::
    // BindToSkeletalMesh, implemented by UClothingAssetCommon).
    const FClothBindOutcome Outcome = RunClothBinding(Payload, /*bAllowAdd*/ true);
    SendAutomationResponse(RequestingSocket, RequestId, Outcome.bSuccess, Outcome.Message, Outcome.Result, Outcome.ErrorCode);
    return true;
}

