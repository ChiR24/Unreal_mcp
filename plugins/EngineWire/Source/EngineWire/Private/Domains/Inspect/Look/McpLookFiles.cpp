// Copyright (c) 2025 EngineWire Contributors
//
// inspect compare_images and delete_look (McpLook.h): looks and images as files in the project. Any two image files are
// compared with FLIP as a look is; a kept look no longer wanted is removed, so it leaves the level's visual regression
// suite (audit_rendering and audit_materials looks, the lighting audits).

#include "Domains/Inspect/Look/McpLookHandlers.h"

#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Inspect/Look/McpLookReply.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

namespace McpLook
{
bool Delete(const FString& Name, TArray<FString>& OutRemoved, FString& OutCode, FString& OutError)
{
    OutCode = TEXT("INVALID_ARGUMENT");
    if (!ValidName(Name, OutError))
    {
        return false;
    }
    const FString Base = BaselineFolder() / Name;
    for (const TCHAR* Extension : {TEXT(".exr"), TEXT(".json")})
    {
        const FString Path = Base + Extension;
        if (!IFileManager::Get().FileExists(*Path))
        {
            continue;
        }
        if (!IFileManager::Get().Delete(*Path))
        {
            OutCode = TEXT("DELETE_FAILED");
            OutError = FString::Printf(TEXT("could not delete %s (open in another program?)"), *Path);
            return false;
        }
        OutRemoved.Add(Path);
    }
    if (OutRemoved.Num() == 0)
    {
        OutCode = TEXT("LOOK_NOT_FOUND");
        OutError = FString::Printf(TEXT("no look named '%s' is kept in Tests/EngineWire/Looks"), *Name);
        return false;
    }
    return true;
}

bool HandleCompareImages(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                         TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    FString ReferencePath, TestPath, Error;
    if (!McpResolveProjectFilePath(GetJsonStringField(Payload, TEXT("reference")), ReferencePath, Error) ||
        !McpResolveProjectFilePath(GetJsonStringField(Payload, TEXT("test")), TestPath, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("SECURITY_VIOLATION"));
        return true;
    }
    TArray<FLinearColor> Reference, Test;
    FIntPoint ReferenceSize, TestSize;
    bool bReferenceFloat = false, bTestFloat = false;
    FString Code;
    if (!ReadImage(ReferencePath, Reference, ReferenceSize, bReferenceFloat, Code, Error) || !ReadImage(TestPath, Test, TestSize, bTestFloat, Code, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, *Code);
        return true;
    }
    if (ReferenceSize != TestSize)
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The images differ in size (%dx%d and %dx%d): FLIP compares "
                                   "pixel for pixel."), ReferenceSize.X, ReferenceSize.Y, TestSize.X, TestSize.Y), TEXT("SIZE_MISMATCH"));
        return true;
    }
    // EXR is scene-referred light unless the caller says the floats are display values.
    const FString Range = GetJsonStringField(Payload, TEXT("dynamicRange"));
    if (!Range.IsEmpty() && !Range.Equals(TEXT("ldr"), ESearchCase::IgnoreCase) && !Range.Equals(TEXT("hdr"), ESearchCase::IgnoreCase))
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("dynamicRange is ldr or hdr."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const ESource Source = Range.IsEmpty() ? (bReferenceFloat && bTestFloat ? ESource::Hdr : ESource::Ldr)
                         : Range.Equals(TEXT("hdr"), ESearchCase::IgnoreCase) ? ESource::Hdr : ESource::Ldr;
    McpFlip::ETone Tone = McpFlip::ETone::Aces;
    if (Payload->HasField(TEXT("toneMapper")) && !McpFlip::ParseTone(GetJsonStringField(Payload, TEXT("toneMapper")), Tone))
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("toneMapper is aces, hable or reinhard."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    double Ppd = 0.0;
    McpFlip::FResult Flip;
    const float Fov = float(GetJsonNumberField(Payload, TEXT("fov"), 90.0));
    if (!ReadPixelsPerDegree(Payload, ReferenceSize, Fov, Ppd, Error) || !Compare(Reference, Test, ReferenceSize, Source, Ppd, Tone, Flip, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const double Threshold = ReadThreshold(Payload);
    TArray<FString> Warnings;
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    FString Area;
    Result->SetStringField(TEXT("verdict"), LookChanged(Flip, Threshold, ReadRegionShare(Payload), &Area) ? TEXT("changed") : TEXT("same"));
    Result->SetNumberField(TEXT("threshold"), Threshold);
    Result->SetStringField(TEXT("widestArea"), Area);
    Result->SetNumberField(TEXT("width"), ReferenceSize.X);
    Result->SetNumberField(TEXT("height"), ReferenceSize.Y);
    Result->SetObjectField(TEXT("flip"), DiffBlock(Flip, nullptr, nullptr, nullptr, Source, FPaths::GetBaseFilename(TestPath),
                                                   ReadRegionThreshold(Payload), Warnings));
    for (const FString& Warning : Warnings)
    {
        McpHandlerUtils::AppendWarning(Result, Warning);
    }
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Mean %s %.4f (threshold %.4f)."),
                                  Flip.bHdr ? TEXT("HDR-FLIP") : TEXT("LDR-FLIP"), Flip.Stats.Mean, Threshold), Result);
    return true;
}
bool HandleDeleteLook(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                      TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    // A look no longer wanted would otherwise stay in the level's visual regression suite (audit_rendering looks).
    const FString Name = GetJsonStringField(Payload, TEXT("name"));
    TArray<FString> Removed;
    FString Code, Error;
    if (!Delete(Name, Removed, Code, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, *Code);
        return true;
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("name"), Name);
    Result->SetArrayField(TEXT("removed"), McpHandlerUtils::ToJsonStringArray(Removed));
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Deleted look '%s'."), *Name), Result);
    return true;
}
} // namespace McpLook
