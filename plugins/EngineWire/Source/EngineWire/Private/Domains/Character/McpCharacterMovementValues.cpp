#include "Domains/Character/McpCharacterHandlers.h"

namespace McpCharacterHandlers
{
static bool HandleMovementScalar(
    UEngineWireSubsystem* Self,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    FCharacterSocket Socket,
    const TCHAR* InputField,
    const FString& Message,
    float UCharacterMovementComponent::* Property,
    bool bAllowNegative = false)
{
    const FString BlueprintPath = GetJsonStringField(Payload, TEXT("blueprintPath"));
    UBlueprint* Blueprint = LoadCharacterBlueprint(Self, RequestId, BlueprintPath, Socket);
    if (!Blueprint)
    {
        return true;
    }

    // An omitted value used to write the engine default over whatever the
    // Blueprint had, and a non-Character Blueprint changed nothing; both
    // answered success.
    double Value = 0.0;
    if (!Payload->TryGetNumberField(FString(InputField), Value))
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is required"), InputField), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    if (Value < 0.0 && !bAllowNegative)
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s cannot be negative. Nothing was changed."), InputField), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    ACharacter* CharCDO = CharacterDefaultsOf(Blueprint);
    if (!CharCDO || !CharCDO->GetCharacterMovement())
    {
        Self->SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("%s is not a Character Blueprint with a movement component"), *BlueprintPath), TEXT("NOT_A_CHARACTER"));
        return true;
    }
    FMcpOwnTransaction Step(FText::FromString(Message));
    (ModifyCharacterDefaults(CharCDO)->*Property) = static_cast<float>(Value);

    FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
    if (!CommitCharacterEdit(Self, RequestId, Blueprint, Socket, Step)) return true;
    // The value the recompiled class holds (compiling reinstances the default object), not the one asked for.
    const ACharacter* Compiled = CharacterDefaultsOf(Blueprint);
    const UCharacterMovementComponent* Movement = Compiled ? Compiled->GetCharacterMovement() : nullptr;
    if (!Movement || !FMath::IsNearlyEqual(Movement->*Property, static_cast<float>(Value)))
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s did not persist onto the compiled class of %s."),
            InputField, *BlueprintPath), TEXT("EDIT_NOT_APPLIED"));
        return true;
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("blueprintPath"), BlueprintPath);
    Result->SetNumberField(FString(InputField), Movement->*Property);
    Self->SendAutomationResponse(Socket, RequestId, true, Message, Result);
    return true;
}

bool HandleSetWalkSpeed(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket)
{
    return HandleMovementScalar(Self, RequestId, Payload, Socket, TEXT("walkSpeed"), TEXT("Walk speed set"), &UCharacterMovementComponent::MaxWalkSpeed);
}

bool HandleSetJumpHeight(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket)
{
    return HandleMovementScalar(Self, RequestId, Payload, Socket, TEXT("jumpHeight"), TEXT("Jump launch speed set"), &UCharacterMovementComponent::JumpZVelocity);
}

bool HandleSetGravityScale(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket)
{
    return HandleMovementScalar(Self, RequestId, Payload, Socket, TEXT("gravityScale"), TEXT("Gravity scale set"), &UCharacterMovementComponent::GravityScale, /*bAllowNegative=*/true);
}

bool HandleSetGroundFriction(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket)
{
    return HandleMovementScalar(Self, RequestId, Payload, Socket, TEXT("groundFriction"), TEXT("Ground friction set"), &UCharacterMovementComponent::GroundFriction);
}

bool HandleSetBrakingDeceleration(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket)
{
    return HandleMovementScalar(Self, RequestId, Payload, Socket, TEXT("brakingDeceleration"), TEXT("Braking deceleration set"), &UCharacterMovementComponent::BrakingDecelerationWalking);
}

bool HandleConfigureCrouch(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket)
{
    const FString BlueprintPath = GetJsonStringField(Payload, TEXT("blueprintPath"));
    UBlueprint* Blueprint = LoadCharacterBlueprint(Self, RequestId, BlueprintPath, Socket);
    if (!Blueprint)
    {
        return true;
    }

    // Each field changes only when sent: setting canCrouch alone used to reset
    // the crouch speed to 300 and the crouched half-height to 44.
    ACharacter* CharCDO = CharacterDefaultsOf(Blueprint);
    UCharacterMovementComponent* Movement = CharCDO ? CharCDO->GetCharacterMovement() : nullptr;
    if (!Movement)
    {
        Self->SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("%s is not a Character Blueprint with a movement component"), *BlueprintPath), TEXT("NOT_A_CHARACTER"));
        return true;
    }
    FMcpOwnTransaction Step(FText::FromString(TEXT("Configure Crouch")));
    ModifyCharacterDefaults(CharCDO);
    if (Payload->HasField(TEXT("crouchSpeed")))
    {
        Movement->MaxWalkSpeedCrouched = static_cast<float>(GetJsonNumberField(Payload, TEXT("crouchSpeed"), 300.0));
    }
    if (Payload->HasField(TEXT("crouchedHalfHeight")))
    {
        Movement->SetCrouchedHalfHeight(static_cast<float>(GetJsonNumberField(Payload, TEXT("crouchedHalfHeight"), 44.0)));
    }
    if (Payload->HasField(TEXT("canCrouch")))
    {
        Movement->NavAgentProps.bCanCrouch = GetJsonBoolField(Payload, TEXT("canCrouch"), true);
    }

    FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
    if (!CommitCharacterEdit(Self, RequestId, Blueprint, Socket, Step)) return true;
    // The compile replaced the defaults object written above: the reply reads the one the class holds now.
    if (const ACharacter* Compiled = CharacterDefaultsOf(Blueprint)) Movement = Compiled->GetCharacterMovement();
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("blueprintPath"), BlueprintPath);
    Result->SetNumberField(TEXT("crouchSpeed"), Movement->MaxWalkSpeedCrouched);
    Result->SetNumberField(TEXT("crouchedHalfHeight"), Movement->GetCrouchedHalfHeight());
    Result->SetBoolField(TEXT("canCrouch"), Movement->NavAgentProps.bCanCrouch);
    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("Crouch configured"), Result);
    return true;
}

}
