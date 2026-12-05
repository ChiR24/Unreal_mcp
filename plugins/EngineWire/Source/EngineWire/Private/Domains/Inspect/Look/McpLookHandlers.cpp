// Copyright (c) 2025 EngineWire Contributors
//
// inspect capture_look and diff_look: a view kept as a baseline and compared later with FLIP (McpLook.h); compare_images
// and delete_look are in McpLookFiles.cpp.

#include "Domains/Inspect/Look/McpLookHandlers.h"

#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Inspect/Look/McpLookReply.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"

namespace McpLook
{
bool HandleCaptureLook(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                       TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    if (RefuseNoRender(Bridge, RequestId, Socket))
    {
        return true;
    }
    UWorld* World = LookWorld();
    FView View;
    FString Code, Error, Path;
    const FString Name = GetJsonStringField(Payload, TEXT("name"));
    if (!ValidName(Name, Error) || !ReadView(World, Payload, View, Code, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, Code.IsEmpty() ? TEXT("INVALID_ARGUMENT") : *Code);
        return true;
    }
    const bool bReplace = GetJsonBoolField(Payload, TEXT("replace"), false);
    if (!bReplace && IFileManager::Get().FileExists(*(BaselineFolder() / (Name + TEXT(".exr")))))
    {
        // Refused before anything is drawn (Save refuses it too, for a look kept meanwhile).
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("a look named '%s' is already kept: send replace true to "
                                   "capture it again"), *Name), TEXT("NAME_TAKEN"));
        return true;
    }
    const int32 Warmup = FMath::Clamp(GetJsonIntField(Payload, TEXT("warmupFrames"), DefaultWarmupFrames), 0, 64);
    double Ppd = 0.0;
    if (!ReadPixelsPerDegree(Payload, View.Size, View.Fov, Ppd, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const FSettledCapture Settled = CaptureSettled(World, View, Warmup, Ppd);
    const TArray<FLinearColor>& Pixels = Settled.Pixels;
    if (Pixels.Num() == 0)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("The capture came back empty."), TEXT("CAPTURE_FAILED"));
        return true;
    }
    if (!Save(Name, View, Pixels, World, Warmup, bReplace, Path, Code, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, *Code);
        return true;
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("name"), Name);
    Result->SetStringField(TEXT("path"), Path);
    Result->SetStringField(TEXT("source"), View.Source == ESource::Hdr ? TEXT("hdr") : TEXT("ldr"));
    Result->SetNumberField(TEXT("width"), View.Size.X);
    Result->SetNumberField(TEXT("height"), View.Size.Y);
    Result->SetObjectField(TEXT("location"), McpHandlerUtils::VectorToJson(View.Location));
    Result->SetObjectField(TEXT("rotation"), McpHandlerUtils::RotatorToJson(View.Rotation));
    Result->SetNumberField(TEXT("fov"), View.Fov);
    if (!View.Camera.IsEmpty())
    {
        Result->SetStringField(TEXT("camera"), View.Camera);
    }
    // The kept frame is one the view had settled on: the residual between it and the capture before it is the difference
    // two captures of the unchanged level have on this machine, the floor a later diff is read against.
    AddSettle(Result, Settled);
    if (Settled.Residual >= 0.0)
    {
        Result->SetNumberField(TEXT("noiseFloor"), McpRoundTo(Settled.Residual, 10000.0));
    }
    if (!Settled.NotSettledWhy.IsEmpty())
    {
        McpHandlerUtils::AppendWarning(Result, FString::Printf(TEXT("The kept frame may be incomplete: %s. Capture it again with replace "
            "true once the editor has finished building."), *Settled.NotSettledWhy));
    }
    else if (!Settled.bSettled)
    {
        McpHandlerUtils::AppendWarning(Result, FString::Printf(TEXT("The view had not settled after %d captures: the last two differ by a "
            "mean FLIP of %.4f (something in it moves or flickers, or its history needs more frames: raise warmupFrames); a diff "
            "against this look needs a threshold above that."), Settled.Captures, Settled.Residual));
    }
    if (Settled.NonFinitePixels > 0)
    {
        McpHandlerUtils::AppendWarning(Result, FString::Printf(TEXT("%d pixel(s) of the capture held a value that is not a number "
            "(the renderer's own output); comparisons read them as black."), Settled.NonFinitePixels));
    }
    // A frame black everywhere holds nothing to compare: a later diff reads any change that stays unlit as no change.
    if (Pixels.Num() > 0 && !Pixels.ContainsByPredicate([](const FLinearColor& P) { return P.R > 0.f || P.G > 0.f || P.B > 0.f; }))
    {
        McpHandlerUtils::AppendWarning(Result, TEXT("The kept frame is black everywhere: nothing in the view is lit (a level "
            "with no light in it, or a camera looking at nothing). A diff against it misses any change that stays unlit; light "
            "the view and keep it again."));
        Result->SetBoolField(TEXT("black"), true);
    }
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Kept look '%s' (%dx%d, %s)."), *Name, View.Size.X,
                                  View.Size.Y, View.Source == ESource::Hdr ? TEXT("hdr") : TEXT("ldr")), Result);
    return true;
}

bool HandleDiffLook(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                    TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    if (RefuseNoRender(Bridge, RequestId, Socket))
    {
        return true;
    }
    UWorld* World = LookWorld();
    const FString Name = GetJsonStringField(Payload, TEXT("name"));
    FView Kept;
    TArray<FLinearColor> Reference;
    TSharedPtr<FJsonObject> Meta;
    FString Code, Error;
    if (!Load(Name, Kept, Reference, Meta, Code, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, *Code);
        return true;
    }
    // The view: the camera named now (as it stands, its post-process included), else the baseline's own camera when it
    // still exists, else the pose the baseline was kept at. The frame is always the baseline's size and source.
    FView View = Kept;
    FString Camera = GetJsonStringField(Payload, TEXT("camera"));
    const bool bAsked = !Camera.IsEmpty();
    Camera = bAsked ? Camera : (GetJsonBoolField(Payload, TEXT("useKeptPose"), false) ? FString() : Kept.Camera);
    FString ViewNote = TEXT("the pose the look was kept at");
    if (!Camera.IsEmpty())
    {
        FView FromCamera;
        if (CameraView(World, Camera, Kept.Size.X, double(Kept.Size.X) / Kept.Size.Y, FromCamera, Code, Error))
        {
            View = FromCamera;
            ViewNote = FString::Printf(TEXT("camera '%s' as it stands now"), *Camera);
        }
        else if (bAsked)
        {
            Bridge.SendAutomationError(Socket, RequestId, Error, *Code);
            return true;
        }
    }
    View.Size = Kept.Size;
    View.Source = Kept.Source;
    const int32 Warmup = FMath::Clamp(GetJsonIntField(Payload, TEXT("warmupFrames"), GetJsonIntField(Meta, TEXT("warmupFrames"), DefaultWarmupFrames)), 0, 64);
    double Ppd = 0.0;
    if (!ReadPixelsPerDegree(Payload, View.Size, View.Fov, Ppd, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const FSettledCapture Settled = CaptureSettled(World, View, Warmup, Ppd);
    const TArray<FLinearColor>& Test = Settled.Pixels;
    McpFlip::ETone Tone = McpFlip::ETone::Aces;
    if (Payload->HasField(TEXT("toneMapper")) && !McpFlip::ParseTone(GetJsonStringField(Payload, TEXT("toneMapper")), Tone))
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("toneMapper is aces, hable or reinhard."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    McpFlip::FResult Flip;
    if (Test.Num() == 0)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("The capture came back empty."), TEXT("CAPTURE_FAILED"));
        return true;
    }
    if (!Compare(Reference, Test, View.Size, View.Source, Ppd, Tone, Flip, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const double Threshold = ReadThreshold(Payload);
    TArray<FString> Warnings;
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    FString Area;
    const bool bSame = !LookChanged(Flip, Threshold, ReadRegionShare(Payload), &Area);
    Result->SetStringField(TEXT("verdict"), bSame ? TEXT("same") : TEXT("changed"));
    Result->SetNumberField(TEXT("threshold"), Threshold);
    Result->SetNumberField(TEXT("regionShare"), ReadRegionShare(Payload));
    Result->SetStringField(TEXT("widestArea"), Area);
    Result->SetStringField(TEXT("name"), Name);
    Result->SetStringField(TEXT("view"), ViewNote);
    AddSettle(Result, Settled);
    if (!Settled.NotSettledWhy.IsEmpty())
    {
        Warnings.Add(FString::Printf(TEXT("The frame compared may be incomplete: %s; part of this difference may be what it missed."),
                                     *Settled.NotSettledWhy));
    }
    else if (!Settled.bSettled)
    {
        Warnings.Add(FString::Printf(TEXT("The view had not settled after %d captures (the last two differ by a mean FLIP of %.4f): part "
                                          "of this difference is the view still changing on its own."), Settled.Captures, Settled.Residual));
    }
    Result->SetObjectField(TEXT("flip"), DiffBlock(Flip, World, &View, &Test, View.Source, Name, ReadRegionThreshold(Payload), Warnings));
    for (const FString& Warning : Warnings)
    {
        McpHandlerUtils::AppendWarning(Result, Warning);
    }
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    Bridge.SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("%s: mean %s %.4f against '%s' (threshold %.4f)."), bSame ? TEXT("Same look") : TEXT("The look changed"),
                        Flip.bHdr ? TEXT("HDR-FLIP") : TEXT("LDR-FLIP"), Flip.Stats.Mean, *Name, Threshold), Result);
    return true;
}

} // namespace McpLook
