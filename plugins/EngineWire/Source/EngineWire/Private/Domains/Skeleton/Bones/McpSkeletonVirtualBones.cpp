#include "Domains/Skeleton/Assets/McpSkeletonAssetLoading.h"
#include "Domains/Skeleton/Assets/McpSkeletonPayload.h"

#include "Animation/Skeleton.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"

bool UEngineWireSubsystem::HandleCreateVirtualBone(
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    FString SkeletonPath = GetJsonStringField(Payload, TEXT("skeletonPath"));
    FString SourceBone = GetJsonStringField(Payload, TEXT("sourceBoneName"));
    FString TargetBone = GetJsonStringField(Payload, TEXT("targetBoneName"));
    FString VirtualBoneName = GetJsonStringField(Payload, TEXT("boneName"));

    if (SkeletonPath.IsEmpty())
    {
        SendAutomationError(RequestingSocket, RequestId, TEXT("skeletonPath is required"), TEXT("MISSING_PARAMETER"));
        return true;
    }

    if (SourceBone.IsEmpty() || TargetBone.IsEmpty())
    {
        SendAutomationError(RequestingSocket, RequestId, TEXT("sourceBoneName and targetBoneName are required"), TEXT("MISSING_PARAMETER"));
        return true;
    }

    FString Error;
    USkeleton* Skeleton = McpSkeletonHandlers::LoadSkeletonFromPathSkel(SkeletonPath, Error);
    if (!Skeleton)
    {
        SendAutomationError(RequestingSocket, RequestId, Error, TEXT("SKELETON_NOT_FOUND"));
        return true;
    }

    // The engine names a virtual bone "VB <name>" and the skeleton editor strips those three characters from every
    // one it shows (a shorter name failed its check). The default here was "VB_...", without the space.
    if (!VirtualBoneName.IsEmpty() && !VirtualBoneName.StartsWith(TEXT("VB ")))
    {
        VirtualBoneName = VirtualBoneNameHelpers::AddVirtualBonePrefix(VirtualBoneName);
    }

    // AddNewVirtualBone does not check that the bones exist; a dangling
    // virtual bone gets saved into the skeleton and later crashes the engine
    // (index -1 during animation compression). Validate first.
    const FReferenceSkeleton& RefSkeleton = Skeleton->GetReferenceSkeleton();
    const TArray<FString> RequiredBones = {SourceBone, TargetBone};
    for (const FString& Bone : RequiredBones)
    {
        if (RefSkeleton.FindBoneIndex(FName(*Bone)) == INDEX_NONE)
        {
            SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("Bone '%s' not found on skeleton %s (use list_bones)"), *Bone, *Skeleton->GetPathName()),
                TEXT("BONE_NOT_FOUND"));
            return true;
        }
    }

    // A name another bone holds: RenameVirtualBone checks nothing, and two bones of one name left lookups finding one.
    if (!VirtualBoneName.IsEmpty() && RefSkeleton.FindBoneIndex(FName(*VirtualBoneName)) != INDEX_NONE)
    {
        SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("Bone '%s' already exists on skeleton %s (list_bones)"), *VirtualBoneName, *Skeleton->GetPathName()),
            TEXT("BONE_EXISTS"));
        return true;
    }
    // AddNewVirtualBone refuses only a pair it already has; refused here, before anything changes.
    if (Skeleton->GetVirtualBones().ContainsByPredicate([&SourceBone, &TargetBone](const FVirtualBone& VB)
            { return VB.SourceBoneName == FName(*SourceBone) && VB.TargetBoneName == FName(*TargetBone); }))
    {
        SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("A virtual bone from %s to %s already exists (list_virtual_bones)."), *SourceBone, *TargetBone),
            TEXT("VIRTUAL_BONE_EXISTS"));
        return true;
    }
    FName NewVirtualBoneName;
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    {
        // The skeleton's own Modify recorded nothing with no transaction open: Ctrl+Z undid the edit before this one.
        const FMcpAssetEdit Edit(TEXT("Add Virtual Bone"), {Skeleton}, Result);
        Skeleton->AddNewVirtualBone(FName(*SourceBone), FName(*TargetBone), NewVirtualBoneName);
        if (!VirtualBoneName.IsEmpty() && NewVirtualBoneName.ToString() != VirtualBoneName)
        {
            Skeleton->RenameVirtualBone(NewVirtualBoneName, FName(*VirtualBoneName));
            NewVirtualBoneName = FName(*VirtualBoneName);
        }
    }
    Result->SetStringField(TEXT("virtualBoneName"), NewVirtualBoneName.ToString());
    Result->SetStringField(TEXT("sourceBone"), SourceBone);
    Result->SetStringField(TEXT("targetBone"), TargetBone);
    Result->SetStringField(TEXT("skeletonPath"), Skeleton->GetPathName());
    McpSkeletonHandlers::SaveAndReport(Skeleton, Payload, Result);

    SendAutomationResponse(RequestingSocket, RequestId, true,
        FString::Printf(TEXT("Virtual bone '%s' created"), *NewVirtualBoneName.ToString()), Result);
    return true;
}

bool UEngineWireSubsystem::HandleRenameBone(
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    FString SkeletonPath = GetJsonStringField(Payload, TEXT("skeletonPath"));
    FString BoneName = GetJsonStringField(Payload, TEXT("boneName"));
    FString NewBoneName = GetJsonStringField(Payload, TEXT("newBoneName"));

    if (SkeletonPath.IsEmpty() || BoneName.IsEmpty() || NewBoneName.IsEmpty())
    {
        SendAutomationError(RequestingSocket, RequestId,
            TEXT("skeletonPath, boneName, and newBoneName are required"), TEXT("MISSING_PARAMETER"));
        return true;
    }

    FString Error;
    USkeleton* Skeleton = McpSkeletonHandlers::LoadSkeletonFromPathSkel(SkeletonPath, Error);
    if (!Skeleton)
    {
        SendAutomationError(RequestingSocket, RequestId, Error, TEXT("SKELETON_NOT_FOUND"));
        return true;
    }

    const FName BoneFName(*BoneName);
    if (Skeleton->GetVirtualBones().ContainsByPredicate([&BoneFName](const FVirtualBone& VB) { return VB.VirtualBoneName == BoneFName; }))
    {
        const FString NewVirtualName = NewBoneName.StartsWith(TEXT("VB ")) ? NewBoneName : VirtualBoneNameHelpers::AddVirtualBonePrefix(NewBoneName);
        // A name another bone holds, as on create: two bones of one name left lookups finding one.
        if (FName(*NewVirtualName) != BoneFName && Skeleton->GetReferenceSkeleton().FindBoneIndex(FName(*NewVirtualName)) != INDEX_NONE)
        {
            SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("Bone '%s' already exists on skeleton %s (list_bones)"), *NewVirtualName, *Skeleton->GetPathName()),
                TEXT("BONE_EXISTS"));
            return true;
        }
        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        {
            const FMcpAssetEdit Edit(TEXT("Rename Virtual Bone"), {Skeleton}, Result);
            Skeleton->RenameVirtualBone(FName(*BoneName), FName(*NewVirtualName));
        }
        Result->SetStringField(TEXT("oldName"), BoneName);
        Result->SetStringField(TEXT("newName"), NewVirtualName);
        Result->SetBoolField(TEXT("isVirtualBone"), true);
        McpSkeletonHandlers::SaveAndReport(Skeleton, Payload, Result);

        SendAutomationResponse(RequestingSocket, RequestId, true,
            FString::Printf(TEXT("Virtual bone renamed from '%s' to '%s'"), *BoneName, *NewVirtualName), Result);
        return true;
    }

    // For regular bones, renaming is not directly supported without reimporting
    // We can rename bone mappings in animation assets though
    SendAutomationError(RequestingSocket, RequestId,
        TEXT("Renaming non-virtual bones is not supported. Only virtual bones can be renamed at runtime. To rename regular bones, reimport the skeletal mesh with updated bone names."),
        TEXT("OPERATION_NOT_SUPPORTED"));
    return true;
}

bool UEngineWireSubsystem::HandleListVirtualBones(
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    FString SkeletonPath = GetJsonStringField(Payload, TEXT("skeletonPath"));
    FString SkeletalMeshPath = GetJsonStringField(Payload, TEXT("skeletalMeshPath"));

    if (SkeletonPath.IsEmpty() && SkeletalMeshPath.IsEmpty())
    {
        SendAutomationError(RequestingSocket, RequestId,
            TEXT("skeletonPath or skeletalMeshPath is required"), TEXT("MISSING_PARAMETER"));
        return true;
    }
    FString Error;
    USkeleton* Skeleton = McpSkeletonHandlers::LoadSkeletonOrMeshSkeleton(SkeletonPath.IsEmpty() ? SkeletalMeshPath : SkeletonPath, Error);
    if (!Skeleton)
    {
        SendAutomationError(RequestingSocket, RequestId, Error, TEXT("SKELETON_NOT_FOUND"));
        return true;
    }

    TArray<TSharedPtr<FJsonValue>> VirtualBoneArray;
    for (const FVirtualBone& VB : Skeleton->GetVirtualBones())
    {
        TSharedPtr<FJsonObject> VBObj = McpHandlerUtils::CreateResultObject();
        VBObj->SetStringField(TEXT("name"), VB.VirtualBoneName.ToString());
        VBObj->SetStringField(TEXT("sourceBone"), VB.SourceBoneName.ToString());
        VBObj->SetStringField(TEXT("targetBone"), VB.TargetBoneName.ToString());
        VirtualBoneArray.Add(MakeShared<FJsonValueObject>(VBObj));
    }

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("skeletonPath"), Skeleton->GetPathName());
    Result->SetArrayField(TEXT("virtualBones"), VirtualBoneArray);
    Result->SetNumberField(TEXT("count"), VirtualBoneArray.Num());

    SendAutomationResponse(RequestingSocket, RequestId, true,
        FString::Printf(TEXT("Found %d virtual bones"), VirtualBoneArray.Num()), Result);
    return true;
}

bool UEngineWireSubsystem::HandleDeleteVirtualBone(
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    FString SkeletonPath = GetJsonStringField(Payload, TEXT("skeletonPath"));
    FString VirtualBoneName = GetJsonStringField(Payload, TEXT("virtualBoneName"));

    if (SkeletonPath.IsEmpty() || VirtualBoneName.IsEmpty())
    {
        SendAutomationError(RequestingSocket, RequestId,
            TEXT("skeletonPath and virtualBoneName are required"), TEXT("MISSING_PARAMETER"));
        return true;
    }

    FString Error;
    USkeleton* Skeleton = McpSkeletonHandlers::LoadSkeletonFromPathSkel(SkeletonPath, Error);
    if (!Skeleton)
    {
        SendAutomationError(RequestingSocket, RequestId, Error, TEXT("SKELETON_NOT_FOUND"));
        return true;
    }

    const FName VirtualBoneFName(*VirtualBoneName);
    if (!Skeleton->GetVirtualBones().ContainsByPredicate(
            [&VirtualBoneFName](const FVirtualBone& VB) { return VB.VirtualBoneName == VirtualBoneFName; }))
    {
        SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("Virtual bone '%s' not found"), *VirtualBoneName), TEXT("VIRTUAL_BONE_NOT_FOUND"));
        return true;
    }

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    {
        const FMcpAssetEdit Edit(TEXT("Delete Virtual Bone"), {Skeleton}, Result);
        Skeleton->RemoveVirtualBones(TArray<FName>{FName(*VirtualBoneName)});
    }
    Result->SetStringField(TEXT("skeletonPath"), SkeletonPath);
    Result->SetStringField(TEXT("virtualBoneName"), VirtualBoneName);
    Result->SetNumberField(TEXT("remainingVirtualBones"), Skeleton->GetVirtualBones().Num());
    McpSkeletonHandlers::SaveAndReport(Skeleton, Payload, Result);

    SendAutomationResponse(RequestingSocket, RequestId, true,
        FString::Printf(TEXT("Virtual bone '%s' deleted"), *VirtualBoneName), Result);
    return true;
}

