// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Inspect/Look/McpLookReply.h"

#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Misc/App.h"
#include "Misc/Paths.h"

namespace McpLook
{
UWorld* LookWorld()
{
    return McpHandlerUtils::GetPlayOrEditorWorld();
}

bool RefuseNoRender(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket)
{
    if (FApp::CanEverRender())
    {
        return false;
    }
    Bridge.SendAutomationError(Socket, RequestId, TEXT("This editor does not render (it was started with -nullrhi), so there is no "
                               "frame to capture: start it with a renderer."), TEXT("RENDERING_UNAVAILABLE"));
    return true;
}

void AddSettle(const TSharedPtr<FJsonObject>& Result, const FSettledCapture& Settled)
{
    TSharedPtr<FJsonObject> Settle = MakeShared<FJsonObject>();
    Settle->SetNumberField(TEXT("captures"), Settled.Captures);
    Settle->SetBoolField(TEXT("settled"), Settled.bSettled);
    if (Settled.Residual >= 0.0)
    {
        Settle->SetNumberField(TEXT("residual"), McpRoundTo(Settled.Residual, 10000.0));
    }
    if (!Settled.NotSettledWhy.IsEmpty())
    {
        Settle->SetStringField(TEXT("reason"), Settled.NotSettledWhy);
    }
    Result->SetObjectField(TEXT("settle"), Settle);
}

TSharedPtr<FJsonObject> DiffBlock(const McpFlip::FResult& Result, UWorld* World, const FView* View, const TArray<FLinearColor>* Test,
                                  ESource Source, const FString& Stem, float RegionThreshold, TArray<FString>& OutWarnings)
{
    TSharedPtr<FJsonObject> Block = Report(Result, World, View, RegionThreshold);
    if (Result.NonFinitePixels > 0)
    {
        OutWarnings.Add(FString::Printf(TEXT("%d pixel(s) of the frames held a value that is not a number (the renderer's own "
                                             "output) and were compared as black."), Result.NonFinitePixels));
    }
    const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/LookDiffs"));
    const FString Base = Folder / (Stem + FDateTime::Now().ToString(TEXT("_%Y%m%d_%H%M%S")));
    TSharedPtr<FJsonObject> Files = MakeShared<FJsonObject>();
    FString Error, Written;
    if (WriteErrorMap(Base + TEXT("_flip.png"), Result, Error))
    {
        Files->SetStringField(TEXT("errorMap"), Base + TEXT("_flip.png"));
    }
    else
    {
        OutWarnings.Add(FString::Printf(TEXT("The error map was not written: %s"), *Error));
    }
    if (Test && WriteCapture(Base + TEXT("_test"), *Test, Result.Size, Source, Written, Error))
    {
        Files->SetStringField(TEXT("test"), Written);
    }
    Block->SetObjectField(TEXT("files"), Files);
    return Block;
}

double ReadThreshold(const TSharedPtr<FJsonObject>& Payload)
{
    return FMath::Clamp(GetJsonNumberField(Payload, TEXT("threshold"), DefaultThreshold), 0.0, 1.0);
}

float ReadRegionThreshold(const TSharedPtr<FJsonObject>& Payload)
{
    return float(FMath::Clamp(GetJsonNumberField(Payload, TEXT("regionThreshold"), 0.5), 0.01, 1.0));
}

double ReadRegionShare(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field)
{
    return FMath::Clamp(GetJsonNumberField(Payload, Field, DefaultRegionShare), 0.0001, 1.0);
}
} // namespace McpLook
