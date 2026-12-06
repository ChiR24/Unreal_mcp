#include "Core/Compatibility/McpVersionCompatibility.h"

#include "EngineWireSubsystem.h"
#include "Domains/Input/McpInputMappingSummaries.h"

#include "AssetToolsModule.h"
#include "EditorAssetLibrary.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Modules/ModuleManager.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetToolsCreate.h"

namespace McpInputHandlers
{
namespace
{
bool ValidateInputAssetNameAndPath(
    UEngineWireSubsystem& Bridge,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
    const FString& RequestId,
    const FString& Name,
    const FString& Path,
    FString& SanitizedPath)
{
    if (Name.IsEmpty() || Path.IsEmpty())
    {
        Bridge.SendAutomationError(RequestingSocket, RequestId,
            TEXT("Name and path are required."), TEXT("INVALID_ARGUMENT"));
        return false;
    }

    SanitizedPath = SanitizeProjectRelativePath(Path);
    if (SanitizedPath.IsEmpty())
    {
        Bridge.SendAutomationError(RequestingSocket, RequestId,
            McpPathRefusalMessage(TEXT("path"), Path),
            TEXT("INVALID_PATH"));
        return false;
    }

    // The engine's own tests (separators and ".." among what they refuse), before CreateAsset answers them with a
    // dialog at the user.
    FString Reason;
    if (!McpAssetToolsCanCreate(SanitizedPath, Name, Reason))
    {
        Bridge.SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("Invalid asset name '%s' in %s: %s"), *Name, *SanitizedPath, *Reason),
            TEXT("INVALID_NAME"));
        return false;
    }

    return true;
}

bool SendExistingInputAssetResponse(
    UEngineWireSubsystem& Bridge,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
    const FString& RequestId,
    UObject* ExistingAsset,
    const TCHAR* Message,
    bool bChanged = false,
    bool bSaved = false)
{
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("assetPath"), ExistingAsset->GetPathName());
    McpHandlerUtils::AddVerification(Result, ExistingAsset);
    // Finding the asset changes nothing, unless the call upgraded the action's value type.
    SetInputChangedAsset(Result, bChanged ? ExistingAsset : nullptr, bSaved);
    Bridge.SendAutomationResponse(RequestingSocket, RequestId, true, Message, Result);
    return true;
}

bool SaveNewInputAssetResponse(
    UEngineWireSubsystem& Bridge,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
    const FString& RequestId,
    UObject* NewAsset,
    const TCHAR* Message,
    const TCHAR* FailureMessage)
{
    if (!NewAsset)
    {
        Bridge.SendAutomationError(RequestingSocket, RequestId, FailureMessage, TEXT("CREATION_FAILED"));
        return true;
    }

    const bool bSaved = SaveLoadedAssetThrottled(NewAsset, true);
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("assetPath"), NewAsset->GetPathName());
    McpHandlerUtils::AddVerification(Result, NewAsset);
    SetInputChangedAsset(Result, NewAsset, bSaved);
    Bridge.SendAutomationResponse(RequestingSocket, RequestId, true, Message, Result);
    return true;
}
}

bool HandleCreateInputAction(
    UEngineWireSubsystem& Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    FString Name;
    Payload->TryGetStringField(TEXT("name"), Name);
    FString Path;
    Payload->TryGetStringField(TEXT("path"), Path);

    FString SanitizedPath;
    if (!ValidateInputAssetNameAndPath(Bridge, RequestingSocket, RequestId, Name, Path, SanitizedPath))
    {
        return true;
    }

    // Optional value type: "digital" (default), "axis1d", "axis2d", "axis3d".
    // Movement/look actions need axes; without this param every InputAction was
    // born Digital (bool) and could not carry 2D/3D axis values.
    // Any case; "digital"/"bool" are EInputActionValueType::Boolean, and the enum index ("0".."3") also works.
    const FString ValueType = GetJsonStringField(Payload, TEXT("valueType"));
    const UEnum* ValueTypeEnum = StaticEnum<EInputActionValueType>();
    const FString ValueTypeName = ValueType.Equals(TEXT("digital"), ESearchCase::IgnoreCase) ||
            ValueType.Equals(TEXT("bool"), ESearchCase::IgnoreCase) ? FString(TEXT("Boolean")) : ValueType;
    const int64 RequestedValueType = ValueType.IsNumeric()
        ? FCString::Atoi64(*ValueType) : ValueTypeEnum->GetValueByNameString(ValueTypeName);
    if (!ValueType.IsEmpty() && (RequestedValueType < 0 || RequestedValueType >= ValueTypeEnum->GetMaxEnumValue()))
    {
        Bridge.SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("Invalid valueType '%s'. Use digital, axis1d, axis2d, or axis3d."), *ValueType),
            TEXT("INVALID_ARGUMENT"));
        return true;
    }

    const FString FullPath = FString::Printf(TEXT("%s/%s"), *SanitizedPath, *Name);
    if (McpAssetExists(FullPath))
    {
        UInputAction* ExistingAction = Cast<UInputAction>(McpLoadAsset(FullPath));
        if (!ExistingAction)
        {
            Bridge.SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("Asset already exists at %s but is not an InputAction"), *FullPath),
                TEXT("ASSET_TYPE_MISMATCH"));
            return true;
        }

        // Existing asset: apply a newly supplied valueType so an action created
        // before this param existed can be upgraded in place.
        const bool bUpgrade = !ValueType.IsEmpty() &&
            ExistingAction->ValueType != static_cast<EInputActionValueType>(RequestedValueType);
        bool bSaved = false;
        if (bUpgrade)
        {
            ExistingAction->Modify();
            ExistingAction->ValueType = static_cast<EInputActionValueType>(RequestedValueType);
            bSaved = SaveLoadedAssetThrottled(ExistingAction, true);
        }

        return SendExistingInputAssetResponse(
            Bridge, RequestingSocket, RequestId, ExistingAction,
            bUpgrade ? TEXT("Input Action already existed; its value type was changed to the one requested.")
                     : TEXT("Input Action already exists."),
            bUpgrade, bSaved);
    }

    FString MakeError, MakeCode;
    UObject* NewAsset = McpCreateAssetChecked(Name, SanitizedPath, UInputAction::StaticClass(), nullptr, MakeError, MakeCode);
    if (!NewAsset)
    {
        Bridge.SendAutomationError(RequestingSocket, RequestId, MakeError, MakeCode);
        return true;
    }
    UInputAction* NewAction = Cast<UInputAction>(NewAsset);
    if (NewAction && !ValueType.IsEmpty())
    {
        NewAction->ValueType = static_cast<EInputActionValueType>(RequestedValueType);
    }
    return SaveNewInputAssetResponse(
        Bridge, RequestingSocket, RequestId, NewAsset,
        TEXT("Input Action created."), TEXT("Failed to create Input Action."));
}

bool HandleCreateInputMappingContext(
    UEngineWireSubsystem& Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    FString Name;
    Payload->TryGetStringField(TEXT("name"), Name);
    FString Path;
    Payload->TryGetStringField(TEXT("path"), Path);

    FString SanitizedPath;
    if (!ValidateInputAssetNameAndPath(Bridge, RequestingSocket, RequestId, Name, Path, SanitizedPath))
    {
        return true;
    }

    const FString FullPath = FString::Printf(TEXT("%s/%s"), *SanitizedPath, *Name);
    if (McpAssetExists(FullPath))
    {
        UInputMappingContext* ExistingContext = Cast<UInputMappingContext>(McpLoadAsset(FullPath));
        if (!ExistingContext)
        {
            Bridge.SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("Asset already exists at %s but is not an InputMappingContext"), *FullPath),
                TEXT("ASSET_TYPE_MISMATCH"));
            return true;
        }

        return SendExistingInputAssetResponse(
            Bridge, RequestingSocket, RequestId, ExistingContext, TEXT("Input Mapping Context already exists."));
    }

    FString MakeError, MakeCode;
    UObject* NewAsset = McpCreateAssetChecked(Name, SanitizedPath, UInputMappingContext::StaticClass(), nullptr, MakeError, MakeCode);
    if (!NewAsset)
    {
        Bridge.SendAutomationError(RequestingSocket, RequestId, MakeError, MakeCode);
        return true;
    }
    return SaveNewInputAssetResponse(
        Bridge, RequestingSocket, RequestId, NewAsset,
        TEXT("Input Mapping Context created."), TEXT("Failed to create Input Mapping Context."));
}
}
