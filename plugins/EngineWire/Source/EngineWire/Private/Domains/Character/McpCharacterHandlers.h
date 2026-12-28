#pragma once

#include "CoreMinimal.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileError.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpOwnTransaction.h"
#include "Safety/McpSafeOperations.h"

#include "Dom/JsonObject.h"

#include "Animation/AnimBlueprint.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SkeletalMesh.h"
#include "Factories/BlueprintFactory.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpCharacterHandlers
{
using FCharacterSocket = TSharedPtr<FMcpBridgeWebSocket>;

UBlueprint* CreateCharacterBlueprintAsset(const FString& Path, const FString& Name, UClass* ParentClass, FString& OutError);
UBlueprint* LoadCharacterBlueprint(UEngineWireSubsystem* Self, const FString& RequestId, const FString& BlueprintPath, FCharacterSocket Socket);
// Stands the body on the capsule's bottom with its front along +X, where neither the call (meshOffset, meshRotation) nor a parent class
// nor an earlier edit has placed it: a new Mesh is at the capsule's centre, half in the air, and a mannequin looks to its left. Result
// takes the place it has.
void StandMeshInCapsule(ACharacter& Defaults, const TSharedPtr<FJsonObject>& Payload, const TSharedPtr<FJsonObject>& Result);
// The Blueprint's class default object as a Character, as it is now (a compile replaces it); null for another class or
// before the first compile.
inline ACharacter* CharacterDefaultsOf(const UBlueprint* Blueprint)
{
    return Blueprint->GeneratedClass ? Cast<ACharacter>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr;
}

// Call before a configure_* write to the Character defaults: Modify() on the CDO and its CharacterMovement marks the
// Blueprint's package dirty and tells editor listeners. The class defaults are not transactional, so no undo entry is
// recorded, and the change journal skips default objects. Returns the movement component.
inline UCharacterMovementComponent* ModifyCharacterDefaults(ACharacter* CharCDO)
{
    CharCDO->Modify();
    UCharacterMovementComponent* Movement = CharCDO->GetCharacterMovement();
    if (Movement)
    {
        Movement->Modify();
    }
    return Movement;
}

// Compiles (so added variables are usable) and saves one configure_* edit.
// Every configure call used to compile only, answer "configured", and lose the change
// when the editor closed. False once the COMPILE_FAILED or SAVE_FAILED error has been sent;
// a Blueprint that does not compile is not saved (it was, and the reply said configured).
// Step is the edit's undo step: it closes here, before the compile (which replaces the defaults object) and the save. A
// refusal before any write leaves it empty, and the editor drops an empty step.
inline bool CommitCharacterEdit(UEngineWireSubsystem* Self, const FString& RequestId, UBlueprint* Blueprint, FCharacterSocket Socket,
                                FMcpOwnTransaction& Step)
{
    Step.Keep();
    FString CompileError;
    if (!McpCompileBlueprintWithError(Blueprint, CompileError))
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s was changed in the editor but does not compile, so "
            "it was NOT saved: %s"), *Blueprint->GetPathName(), CompileError.IsEmpty() ? TEXT("the compiler gave no reason") : *CompileError),
            TEXT("COMPILE_FAILED"));
        return false;
    }
    if (McpSafeAssetSave(Blueprint))
    {
        return true;
    }
    Self->SendAutomationError(Socket, RequestId, FString::Printf(
        TEXT("%s was changed in the editor but could not be saved to disk."), *Blueprint->GetPathName()), TEXT("SAVE_FAILED"));
    return false;
}

bool HandleCreateCharacterBlueprint(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket);
bool HandleConfigureCapsuleComponent(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket);
bool HandleConfigureMeshComponent(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket);
bool HandleConfigureCameraComponent(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket);
// configure_camera_component view first_person (McpCharacterCameraView.cpp), and the camera it makes.
bool HandleFirstPersonCamera(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket,
                             UBlueprint* Blueprint);
inline FName FirstPersonCameraName() { return FName(TEXT("FirstPersonCamera")); }
bool HandleConfigureMovementSpeeds(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket);
bool HandleConfigureJump(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket);
bool HandleConfigureRotation(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket);
bool HandleConfigureNavMovement(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket);
bool HandleSetupMovement(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket);
bool HandleSetWalkSpeed(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket);
bool HandleSetJumpHeight(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket);
bool HandleSetGravityScale(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket);
bool HandleSetGroundFriction(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket);
bool HandleSetBrakingDeceleration(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket);
bool HandleConfigureCrouch(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket);
// compile_camera_envelope (bCompile) and audit_camera_envelope: defined and registered by the GameplayAI pack
// (its Domains/Character/Envelope).
bool HandleCameraEnvelope(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket, bool bCompile);
bool HandleGetCharacterInfo(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket);
}
