// Copyright (c) 2025 EngineWire Contributors
// inspect audit_store_shots (McpStoreShots.h): a folder or a list of images held to a store's spec (McpStoreSpec.h).
#include "Domains/Inspect/Store/McpStoreShots.h"

#include "Domains/Inspect/Store/McpStoreShotsViews.h"
#include "Domains/Inspect/Store/McpStoreSpec.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"

namespace McpStoreShots
{
bool HandleAudit(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                 TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    using namespace McpStoreShots::Views;
    FString Error;
    TArray<FString> Files;
    const TArray<FString> Named = McpHandlerUtils::GetStringArrayField(Payload, TEXT("files"));
    const FString Asked = GetJsonStringField(Payload, TEXT("folder"));
    if (Named.Num() > 0 && !Asked.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("Give folder or files, not both."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    if (Named.Num() == 0 && Asked.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("Give the folder the shots are in, or the files."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    for (const FString& Name : Named)
    {
        FString Path, Safe;
        if (!McpResolveProjectFilePath(Name, Path, Safe, Error))
        {
            Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("SECURITY_VIOLATION"));
            return true;
        }
        if (!IFileManager::Get().FileExists(*Path))
        {
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is not there."), *Name), TEXT("FILES_NOT_FOUND"));
            return true;
        }
        Files.Add(Path);
    }
    if (!Asked.IsEmpty())
    {
        FString Folder, Safe;
        if (!McpResolveProjectFilePath(Asked, Folder, Safe, Error))
        {
            Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("SECURITY_VIOLATION"));
            return true;
        }
        Files = ImagesIn(Folder);
        if (!IFileManager::Get().DirectoryExists(*Folder) || Files.Num() == 0)
        {
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No images in %s."), *Asked), TEXT("FILES_NOT_FOUND"));
            return true;
        }
    }
    // Every image is decoded and every pair compared: a folder is held to the bound files has, before any is read.
    if (Files.Num() > MaxAuditImages)
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%d images to audit; one audit reads at most %d: name up to %d with files, or "
                                   "audit a folder holding fewer."), Files.Num(), MaxAuditImages, MaxAuditImages), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    FSpec Spec;
    if (!ReadSpec(Payload, Spec, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    int32 Findings = 0;
    TSharedPtr<FJsonObject> Result = AuditFiles(Files, Spec, Findings);
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    Bridge.SendAutomationResponse(Socket, RequestId, true,
                                  Findings == 0 ? FString::Printf(TEXT("%d images meet the store spec."), Files.Num())
                                                : FString::Printf(TEXT("%d images break the store spec %d times."), Files.Num(), Findings),
                                  Result);
    return true;
}
} // namespace McpStoreShots
