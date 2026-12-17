// Copyright (c) 2025 EngineWire Contributors

#include "McpPhysicsLook.h"

#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"

namespace McpPhysicsLook
{
TSharedPtr<FJsonObject> Edit(const TCHAR* Kind, const TCHAR* Id, TFunctionRef<void(FJsonObject&)> Fill)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("edit"), Kind);
    if (Id)
    {
        Out->SetStringField(TEXT("id"), Id);
    }
    Fill(*Out);
    return Out;
}

TSharedPtr<FJsonValue> Link(const FString& From, const FString& To)
{
    return MakeShared<FJsonValueObject>(Edit(TEXT("connect_nodes"), nullptr, [&](FJsonObject& O) { O.SetStringField(TEXT("from"), From), O.SetStringField(TEXT("to"), To); }));
}

TSharedPtr<FJsonValue> Scalar(const TCHAR* Id, const TCHAR* Name, double Default)
{
    return MakeShared<FJsonValueObject>(Edit(TEXT("add_scalar_parameter"), Id, [&](FJsonObject& O) { O.SetStringField(TEXT("parameterName"), Name), O.SetNumberField(TEXT("defaultValue"), Default); }));
}

TSharedPtr<FJsonValue> Colour(const TCHAR* Id, const TCHAR* Name, const FVector& Default)
{
    return MakeShared<FJsonValueObject>(Edit(TEXT("add_vector_parameter"), Id, [&](FJsonObject& O) {
        O.SetStringField(TEXT("parameterName"), Name);
        O.SetArrayField(TEXT("defaultValue"), {MakeShared<FJsonValueNumber>(Default.X), MakeShared<FJsonValueNumber>(Default.Y), MakeShared<FJsonValueNumber>(Default.Z)});
    }));
}

TSharedPtr<FJsonValue> Math(const TCHAR* Id, const TCHAR* Operation, double ConstB)
{
    return MakeShared<FJsonValueObject>(Edit(TEXT("add_math_node"), Id, [&](FJsonObject& O) {
        O.SetStringField(TEXT("operation"), Operation);
        if (ConstB >= 0.0)
        {
            O.SetNumberField(TEXT("constB"), ConstB);
        }
    }));
}

bool Run(UEngineWireSubsystem& Bridge, const FString& Id, const TSharedPtr<FJsonObject>& Payload, const TCHAR* FailCode, FString& Why, FString& Code)
{
    // the material actions live under manage_asset, routed by subAction as a call's are
    bool bTaken = false;
    const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&] { bTaken = Bridge.RunHandlerInProcess(Id, TEXT("manage_asset"), Payload, nullptr); }, false);
    // every look action is called with save true: one that answers success but says its asset was not saved left the
    // asset in memory only, which a compile reporting what it wrote must not count as written
    bool bSaved = true;
    if (Reply.bSuccess && (!Reply.Result.IsValid() || !Reply.Result->TryGetBoolField(TEXT("saved"), bSaved) || bSaved))
    {
        return true;
    }
    if (Reply.bSuccess)
    {
        Why = FString::Printf(TEXT("%s, but its asset was not saved"), *Reply.Message);
        Code = TEXT("SAVE_FAILED");
        return false;
    }
    Why = Reply.bCaptured ? Reply.Message : bTaken ? FString(TEXT("the material action gave no answer")) : FString(TEXT("no handler took the material action"));
    Code = Reply.ErrorCode.IsEmpty() ? FailCode : Reply.ErrorCode;
    return false;
}

FString AssetName(const FString& In)
{
    const FString Kept = SanitizeAssetName(In);
    return Kept.Len() < 64 ? Kept : SanitizeAssetName(Kept.Left(55) + FString::Printf(TEXT("_%08x"), FCrc::StrCrc32(*In)));
}
} // namespace McpPhysicsLook
