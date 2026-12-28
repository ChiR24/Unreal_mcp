#include "Domains/Character/McpCharacterHandlers.h"
#include "Domains/Skeleton/SkinWeights/McpSkeletonSkinWeightSource.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPLoadOrReply.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"

namespace McpCharacterHandlers
{
UBlueprint* CreateCharacterBlueprintAsset(const FString& Path, const FString& Name, UClass* ParentClass, FString& OutError)
{
    const FString FullPath = Path / Name;
    if (!IsValidAssetPath(FullPath))
    {
        OutError = FString::Printf(TEXT("Invalid asset path: '%s'. Path must start with '/', cannot contain '..' or '//'."), *FullPath);
        return nullptr;
    }
    if (McpAssetExists(FullPath))
    {
        OutError = FString::Printf(TEXT("Asset already exists at path: %s"), *FullPath);
        return nullptr;
    }

    UPackage* Package = McpCreatePackageOrNull(FullPath);
    if (!Package)
    {
        OutError = FString::Printf(TEXT("Failed to create package: %s"), *FullPath);
        return nullptr;
    }

    UBlueprint* Blueprint = McpNewBlueprint(Package, FName(*Name), ParentClass ? ParentClass : ACharacter::StaticClass());
    if (!Blueprint)
    {
        OutError = TEXT("Failed to create character blueprint");
        return nullptr;
    }

    FAssetRegistryModule::AssetCreated(Blueprint);
    Blueprint->MarkPackageDirty();
    return Blueprint;
}

UBlueprint* LoadCharacterBlueprint(UEngineWireSubsystem* Self, const FString& RequestId, const FString& BlueprintPath, FCharacterSocket Socket)
{
    if (BlueprintPath.IsEmpty())
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("Missing blueprintPath."), TEXT("INVALID_ARGUMENT"));
        return nullptr;
    }

    UBlueprint* Blueprint = McpLoadBlueprintOrReply(Self, Socket, RequestId, BlueprintPath);
    if (!Blueprint)
    {
        return nullptr;
    }
    // Every character action edits the Character defaults: on another Blueprint the movement, jump, rotation, mesh
    // and camera edits wrote nothing, then compiled, saved and answered "configured".
    const ACharacter* CharacterDefaults = CharacterDefaultsOf(Blueprint);
    if (!CharacterDefaults || !CharacterDefaults->GetCharacterMovement())
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is not a Character Blueprint with a CharacterMovement "
            "component (its parent is %s); nothing was changed."), *BlueprintPath, Blueprint->ParentClass ? *Blueprint->ParentClass->GetName() : TEXT("none")),
            TEXT("NOT_A_CHARACTER"));
        return nullptr;
    }
    return Blueprint;
}

namespace
{
// The way a body faces in its own space: right x up, where right is told by the bones that have a twin on the other side (thigh_l and
// thigh_r). Zero for a skeleton that names none so.
FVector FrontOf(const FReferenceSkeleton& Skeleton)
{
    TArray<FName> Names;
    TArray<FTransform> Poses;
    for (int32 Bone = 0; Bone < Skeleton.GetNum(); ++Bone)
    {
        const int32 Parent = Skeleton.GetParentIndex(Bone);
        Names.Add(Skeleton.GetBoneName(Bone));
        Poses.Add(Parent == INDEX_NONE ? Skeleton.GetRefBonePose()[Bone] : Skeleton.GetRefBonePose()[Bone] * Poses[Parent]);
    }
    FVector Right = FVector::ZeroVector;
    for (int32 Bone = 0; Bone < Names.Num(); ++Bone)
    {
        bool bLeft = false;
        const FName Twin = McpSkinSource::MirroredBoneName(Names[Bone], Names, &bLeft);
        Right += bLeft ? Poses[Names.IndexOfByKey(Twin)].GetLocation() - Poses[Bone].GetLocation() : FVector::ZeroVector;
    }
    Right.Z = 0.0;
    return FVector::CrossProduct(Right, FVector::UpVector).GetSafeNormal();
}
} // namespace

void StandMeshInCapsule(ACharacter& Defaults, const TSharedPtr<FJsonObject>& Payload, const TSharedPtr<FJsonObject>& Result)
{
    USkeletalMeshComponent* const Body = Defaults.GetMesh();
    const USkeletalMesh* const Mesh = Body ? MCP_SKELETAL_MESH_ASSET(Body) : nullptr;
    if (!Mesh || !Defaults.GetCapsuleComponent())
    {
        return;
    }
    if (!Payload->HasField(TEXT("meshOffset")) && Body->GetRelativeLocation().IsNearlyZero())
    {
        const FBoxSphereBounds Bounds = Mesh->GetImportedBounds();
        const double Lowest = (Bounds.Origin.Z - Bounds.BoxExtent.Z) * Body->GetRelativeScale3D().Z;
        // To the centimetre: a sole a hair below its origin makes no odd number.
        Body->SetRelativeLocation(FVector(0.0, 0.0, FMath::RoundToDouble(-Defaults.GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight() - Lowest)));
    }
    const FVector Front = FrontOf(Mesh->GetRefSkeleton());
    if (!Payload->HasField(TEXT("meshRotation")) && Body->GetRelativeRotation().IsNearlyZero() && !Front.IsZero())
    {
        // A body is modelled along an axis; what a hand held forward adds to its bones' sides is not its way.
        Body->SetRelativeRotation(FRotator(0.0, 0.0 - FMath::GridSnap(Front.Rotation().Yaw, 90.0), 0.0));
    }
    Result->SetObjectField(TEXT("meshOffset"), McpHandlerUtils::VectorToJson(Body->GetRelativeLocation()));
    Result->SetObjectField(TEXT("meshRotation"), McpHandlerUtils::RotatorToJson(Body->GetRelativeRotation()));
}

}
