// Copyright (c) 2025 EngineWire Contributors
//
// The assets a puzzle compile writes before it touches the level (McpPuzzleDirector.h): a plain material per kind of
// element in the puzzle folder (made through the material tools, shared by the puzzles kept there), and the puzzle's
// own probe character Blueprint, a child of the body's class whose movement in the air is the model's. Every path is
// checked before anything is written, so a compile that could not write one refuses with nothing written.

#include "Puzzle/McpPuzzleDirector.h"

#include "McpPhysicsLook.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperationsAssetSave.h"

namespace McpPuzzle
{
namespace
{
const TCHAR* const AssetKinds[LookCount] = {TEXT("Crate"), TEXT("Plate"), TEXT("Gate"), TEXT("Bridge")};

FVector AssetColour(int32 Look)
{
    static const FVector Colours[LookCount] = {FVector(0.42, 0.25, 0.1), FVector(0.9, 0.7, 0.05), FVector(0.7, 0.08, 0.06), FVector(0.55, 0.4, 0.22)};
    return Colours[Look];
}

/** Whether PackagePath may hold the asset of Class this compile keeps there: room for a new one (Found null), or one of
 *  that class the caller may change (Found it); false with Why and Code otherwise. */
bool AssetSlot(const FString& PackagePath, const UClass& Class, UObject*& Found, FString& Why, FString& Code)
{
    Found = nullptr;
    if (McpCheckNewAssetPath(PackagePath, Why, Code))
    {
        return true;
    }
    if (Code != TEXT("ASSET_ALREADY_EXISTS"))
    {
        return false;
    }
    UObject* There = McpLoadAsset(PackagePath);
    if (!There || !There->IsA(&Class))
    {
        Why = FString::Printf(TEXT("%s holds an asset that is not a %s, where the puzzle keeps its own: give puzzleFolder another folder, or actorName another name."), *PackagePath,
                              *Class.GetName());
        Code = TEXT("ASSET_TYPE_MISMATCH");
        return false;
    }
    Found = There;
    Why.Reset(), Code.Reset();
    return true;
}
} // namespace

bool CheckAssets(const FSpec& Spec, const FString& Folder, const FString& Prefix, FAssets& Out, FString& Why, FString& Code)
{
    for (int32 K = 0; K < LookCount; ++K)
    {
        UObject* Found = nullptr;
        Out.Looks[K] = Folder / McpPhysicsLook::AssetName(FString::Printf(TEXT("M_Puzzle_%s"), AssetKinds[K]));
        if (!AssetSlot(Out.Looks[K], *UMaterialInterface::StaticClass(), Found, Why, Code))
        {
            return false;
        }
        Out.Found[K] = Cast<UMaterialInterface>(Found);
    }
    UObject* Probe = nullptr;
    Out.Probe = Folder / McpPhysicsLook::AssetName(TEXT("BP_") + Prefix + TEXT("_Probe"));
    if (!AssetSlot(Out.Probe, *UBlueprint::StaticClass(), Probe, Why, Code))
    {
        return false;
    }
    Out.ProbeFound = Cast<UBlueprint>(Probe);
    const UClass* Own = Out.ProbeFound ? Out.ProbeFound->GeneratedClass.Get() : nullptr;
    if (Out.ProbeFound && !(Own && Own->IsChildOf(ACharacter::StaticClass())))
    {
        Why = FString::Printf(TEXT("%s is not a character Blueprint, where the puzzle keeps its probe: give puzzleFolder another folder, or actorName another name."), *Out.Probe);
        Code = TEXT("ASSET_TYPE_MISMATCH");
        return false;
    }
    Out.ProbeParent = Spec.Body.ClassPath.IsEmpty() ? ACharacter::StaticClass() : ResolveClassByName(Spec.Body.ClassPath);
    if (!Out.ProbeParent || (Own && Out.ProbeParent->IsChildOf(Own)))
    {
        Why = Out.ProbeParent ? FString::Printf(TEXT("character.classPath %s is the puzzle's own probe, or derives from it."), *Spec.Body.ClassPath)
                              : FString::Printf(TEXT("character.classPath %s no longer loads."), *Spec.Body.ClassPath);
        Code = Out.ProbeParent ? TEXT("INVALID_ARGUMENT") : TEXT("PROBE_FAILED");
        return false;
    }
    return true;
}

bool MakeLooks(UEngineWireSubsystem& Bridge, const FString& RequestId, const FAssets& Assets, TArray<UMaterialInterface*>& Looks, TArray<FString>& Saved,
               FString& Why, FString& Code)
{
    Looks.Init(nullptr, LookCount);
    for (int32 K = 0; K < LookCount; ++K)
    {
        Looks[K] = Assets.Found[K];
        if (Looks[K])
        {
            continue;
        }
        const FString& Path = Assets.Looks[K];
        const TSharedPtr<FJsonObject> Create = MakeShared<FJsonObject>();
        Create->SetStringField(TEXT("subAction"), TEXT("create_material")), Create->SetStringField(TEXT("name"), FPackageName::GetShortName(Path));
        Create->SetStringField(TEXT("path"), FPackageName::GetLongPackagePath(Path)), Create->SetBoolField(TEXT("save"), true);
        const TSharedPtr<FJsonObject> Build = MakeShared<FJsonObject>();
        Build->SetStringField(TEXT("subAction"), TEXT("build_material_graph")), Build->SetStringField(TEXT("materialPath"), Path), Build->SetBoolField(TEXT("save"), true);
        Build->SetArrayField(TEXT("operations"), {McpPhysicsLook::Colour(TEXT("tint"), TEXT("Tint"), AssetColour(K)), McpPhysicsLook::Scalar(TEXT("rough"), TEXT("Roughness"), 0.8),
                                                  McpPhysicsLook::Link(TEXT("$tint.RGB"), TEXT("Main.BaseColor")), McpPhysicsLook::Link(TEXT("$rough"), TEXT("Main.Roughness"))});
        if (!McpPhysicsLook::Run(Bridge, RequestId + TEXT("#puzzle_") + AssetKinds[K], Create, TEXT("PUZZLE_LOOK_FAILED"), Why, Code))
        {
            return false;
        }
        Saved.Add(Path);
        if (!McpPhysicsLook::Run(Bridge, RequestId + TEXT("#puzzle_graph_") + AssetKinds[K], Build, TEXT("PUZZLE_LOOK_FAILED"), Why, Code))
        {
            return false;
        }
        Looks[K] = Cast<UMaterialInterface>(McpLoadAsset(Path));
        if (!Looks[K])
        {
            Why = FString::Printf(TEXT("%s was made, but does not load as a material."), *Path), Code = TEXT("PUZZLE_LOOK_FAILED");
            return false;
        }
    }
    return true;
}

UClass* MakeProbe(const FSpec& Spec, UWorld& World, const FAssets& Assets, TArray<FString>& Saved, FString& Why, FString& Code)
{
    UBlueprint* Blueprint = Assets.ProbeFound;
    if (!Blueprint)
    {
        UPackage* Package = McpCreatePackageForNewAsset(Assets.Probe, Why, Code);
        Blueprint = Package ? McpNewBlueprint(Package, *FPackageName::GetShortName(Assets.Probe), Assets.ProbeParent) : nullptr;
        if (!Blueprint)
        {
            Why = Why.IsEmpty() ? FString::Printf(TEXT("No probe character Blueprint could be made at %s."), *Assets.Probe) : Why;
            Code = Code.IsEmpty() ? TEXT("PROBE_FAILED") : Code;
            return nullptr;
        }
        FAssetRegistryModule::AssetCreated(Blueprint);
    }
    else if (Blueprint->ParentClass != Assets.ProbeParent)
    {
        // kept a child of the body's class, as the editor's Reparent does it
        Blueprint->Modify();
        Blueprint->ParentClass = Assets.ProbeParent;
        FBlueprintEditorUtils::RefreshAllNodes(Blueprint);
        FKismetEditorUtilities::CompileBlueprint(Blueprint);
    }
    ACharacter* Defaults = Blueprint->GeneratedClass ? Cast<ACharacter>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr;
    UCharacterMovementComponent* Move = Defaults ? Defaults->GetCharacterMovement() : nullptr;
    if (!Move || !Defaults->GetCapsuleComponent())
    {
        Why = FString::Printf(TEXT("%s is not a probe character Blueprint."), *Assets.Probe), Code = TEXT("PROBE_FAILED");
        return nullptr;
    }
    // one body of the box, flying as the model does: the heaviest gravity and the slowest run, the air control proven
    // with, and the falling braking as one friction (factor 1) and one deceleration; it moves with no controller
    const FBody& Body = Spec.Body;
    Defaults->Modify(), Move->Modify(), Defaults->GetCapsuleComponent()->Modify();
    Move->GravityScale = static_cast<float>(Body.Gravity.Hi / FMath::Max(1.0, FMath::Abs(World.GetGravityZ())));
    Move->MaxWalkSpeed = static_cast<float>(Body.Speed.Lo), Move->MaxAcceleration = static_cast<float>(Body.Accel.Lo);
    Move->AirControl = static_cast<float>(Body.AirControl), Move->AirControlBoostVelocityThreshold = static_cast<float>(Body.BoostBelow);
    Move->BrakingDecelerationFalling = static_cast<float>(Body.AirBrake), Move->FallingLateralFriction = static_cast<float>(Body.AirFriction);
    Move->bUseSeparateBrakingFriction = false, Move->BrakingFrictionFactor = 1.0f;
    Move->bRunPhysicsWithNoController = true;
    Defaults->GetCapsuleComponent()->InitCapsuleSize(static_cast<float>(Body.Radius), static_cast<float>(Body.HalfHeight));
    Defaults->AutoPossessAI = EAutoPossessAI::Disabled;
    Blueprint->MarkPackageDirty();
    if (!McpSafeOperations::McpSafeAssetSave(Blueprint))
    {
        Why = FString::Printf(TEXT("The probe character Blueprint %s could not be saved."), *Assets.Probe), Code = TEXT("SAVE_FAILED");
        return nullptr;
    }
    Saved.Add(Assets.Probe);
    return Blueprint->GeneratedClass;
}
} // namespace McpPuzzle
