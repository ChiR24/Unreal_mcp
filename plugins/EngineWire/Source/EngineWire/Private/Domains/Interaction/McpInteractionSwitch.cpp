#include "Domains/Interaction/McpInteractionPrivate.h"

namespace McpInteractionHandlers
{
namespace
{
// The mesh a pawn works each switch create_interactable makes through, by kind: SwitchMesh on a switch (button,
// pressure plate), LeverHandle on a lever, which carries the same switch logic (SwitchToggle) and tilts that handle.
// configure_switch_properties asked for SwitchMesh alone, so a lever it had made could not be configured.
const TCHAR* const SwitchMeshRoles[] = {TEXT("SwitchMesh"), TEXT("LeverHandle")};

// The SCS name of Blueprint's switch mesh, or empty when it has none of the roles.
FString FindSwitchMesh(const UBlueprint& Blueprint)
{
    if (!Blueprint.SimpleConstructionScript)
    {
        return FString();
    }
    for (const TCHAR* Role : SwitchMeshRoles)
    {
        const bool bHas = Blueprint.SimpleConstructionScript->GetAllNodes().ContainsByPredicate(
            [Role](const USCS_Node* Node) { return Node && Node->GetVariableName().ToString() == Role; });
        if (bHas)
        {
            return Role;
        }
    }
    return FString();
}
} // namespace

bool HandleSwitchAction(
    UEngineWireSubsystem* Subsystem,
    const FString& RequestId,
    const FString& SubAction,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    const FString SwitchType = GetJsonStringField(Payload, TEXT("switchType"), TEXT("button"));
    // Any other name became a toggle switch, stored and echoed as given.
    if ((SubAction == TEXT("create_switch_actor") || SubAction == TEXT("configure_switch_properties")) &&
        !SwitchType.Equals(TEXT("button"), ESearchCase::IgnoreCase) && !SwitchType.Equals(TEXT("lever"), ESearchCase::IgnoreCase) &&
        !SwitchType.Equals(TEXT("pressure_plate"), ESearchCase::IgnoreCase))
    {
        Subsystem->SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("switchType must be button, lever or "
            "pressure_plate, got '%s'. Nothing was changed."), *SwitchType), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    if (SubAction == TEXT("create_switch_actor"))
    {
        UBlueprint* SwitchBP = CreateInteractableBlueprint(Subsystem, RequestId, RequestingSocket, Payload, TEXT("/Game/Interactables"), TEXT("switch"), {
            {USceneComponent::StaticClass(), TEXT("Root"), nullptr, 0.0f},
            {UStaticMeshComponent::StaticClass(), TEXT("SwitchMesh"), nullptr, 0.0f},
            {USphereComponent::StaticClass(), TEXT("InteractionTrigger"), nullptr, 100.0f}});
        if (!SwitchBP)
        {
            return true;
        }
        // create_switch_actor used to echo switchType and store it nowhere.
        const int32 NotApplied = ApplyInteractionVars(SwitchBP, {
            {TEXT("SwitchType"), EInteractionVarType::Name, MakeShared<FJsonValueString>(SwitchType)}});
        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        if (!AuthorSwitchLogic(Subsystem, RequestId, RequestingSocket, SwitchBP, SwitchType, /*bTilt=*/false, Result))
        {
            return true;
        }
        Result->SetStringField(TEXT("switchPath"), SwitchBP->GetPathName());
        Result->SetStringField(TEXT("switchType"), SwitchType);
        Result->SetBoolField(TEXT("propertiesApplied"), NotApplied == 0);
        SendInteractableResult(Subsystem, RequestId, RequestingSocket, SwitchBP, Result,
                               {TEXT("created switch blueprint")}, TEXT("Switch actor created"));
        return true;
    }

    if (SubAction != TEXT("configure_switch_properties"))
    {
        return false;
    }
    UBlueprint* Blueprint = LoadInteractableBlueprint(Subsystem, RequestId, RequestingSocket, Payload,
                                                      TEXT("switchPath"), TEXT("switch"), {});
    if (!Blueprint)
    {
        return true;
    }
    // Checked before anything is written, so configuring a door or a chest never authors switch variables onto it.
    const FString SwitchMesh = FindSwitchMesh(*Blueprint);
    if (SwitchMesh.IsEmpty())
    {
        Subsystem->SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("%s is not a switch blueprint: expected an SCS node SwitchMesh (a switch) or LeverHandle (a lever). "
                                 "Make one with create_interactable kind switch or lever, or target the switch asset."),
                *Blueprint->GetPathName()),
            TEXT("INVALID_OBJECT_TYPE"));
        return true;
    }
    const bool CanToggle = GetJsonBoolField(Payload, TEXT("canToggle"), true);
    const double ResetTime = GetJsonNumberField(Payload, TEXT("resetTime"), 0.0);
    using EType = EInteractionVarType;
    // Only the fields the caller passed are written; defaulting the rest used to reset them.
    const int32 NotApplied = ApplyInteractionVars(Blueprint, {
        {TEXT("SwitchType"), EType::Name, Payload->TryGetField(TEXT("switchType"))},
        {TEXT("bCanToggle"), EType::Bool, Payload->TryGetField(TEXT("canToggle"))},
        {TEXT("bIsActivated"), EType::Bool, nullptr},
        {TEXT("ResetTime"), EType::Float, Payload->TryGetField(TEXT("resetTime"))}});
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    // Another type swaps the logic (a pressure plate holds while stood on, a button or lever flips per press).
    if (Payload->HasField(TEXT("switchType")) &&
        !AuthorSwitchLogic(Subsystem, RequestId, RequestingSocket, Blueprint, SwitchType, /*bTilt=*/false, Result))
    {
        return true;
    }
    if (Payload->HasField(TEXT("switchType"))) { Result->SetStringField(TEXT("switchType"), SwitchType); }
    if (Payload->HasField(TEXT("canToggle"))) { Result->SetBoolField(TEXT("canToggle"), CanToggle); }
    if (Payload->HasField(TEXT("resetTime"))) { Result->SetNumberField(TEXT("resetTime"), ResetTime); }
    Result->SetStringField(TEXT("switchMesh"), SwitchMesh);
    Result->SetBoolField(TEXT("configured"), true);
    Result->SetBoolField(TEXT("propertiesApplied"), NotApplied == 0);
    Result->SetStringField(TEXT("switchPath"), GetJsonStringField(Payload, TEXT("switchPath")));
    SendInteractableResult(Subsystem, RequestId, RequestingSocket, Blueprint, Result,
                           {TEXT("configured switch properties")}, TEXT("Switch properties configured"));
    return true;
}
}
