// Copyright (c) 2025 EngineWire Contributors
//
// inspect capture_views: the open level from several places, as pictures on one numbered sheet. Each is drawn off to the side, as a
// look is (McpLookView.cpp), so the level viewport stays where the user left it. To see a level along the player's way, a session
// had set up a camera of its own, moved it, photographed and put the files together, some two dozen times in one day.

#include "Domains/Inspect/View/McpInspectViewSheet.h"

#include "Core/Requests/McpVisitAssets.h"
#include "Domains/Inspect/Look/McpLookReply.h"
#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/Viewport/McpScreenshotResample.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"

namespace McpInspectHandlers
{
namespace ViewSheet // named: a unity blob merges files, and anonymous helper names collide
{
constexpr double FirstSeconds = 1.5; // drawn before the call goes on over the editor's next frames

struct FDrawing
{
    TSharedPtr<FJsonObject> Payload;
    FString Folder, Why; // Why one picture could not be drawn: none after it is tried
    TArray<FString> Files, Names;
    TArray<TPair<FVector, FRotator>> Places;
};

void Draw(UWorld* World, int32 At, FDrawing& Drawing)
{
    if (!Drawing.Why.IsEmpty())
    {
        return;
    }
    if (!World || World != McpLook::LookWorld())
    {
        Drawing.Why = TEXT("another level was opened, or a game started, meanwhile");
        return;
    }
    TArray<FMcpPlacedView> Views;
    FString Code, File, Error; // Error holds a text after a success too
    if (!McpReadPlacedViews(World, Drawing.Payload, Views, Code, Error))
    {
        Drawing.Why = Error; // an actor it names went meanwhile
        return;
    }
    const McpLook::FView& View = Views[At].View;
    bool bMissesSome = false;
    const TArray<FLinearColor> Pixels = McpLook::Capture(World, View, McpLook::DefaultWarmupFrames, FPlatformTime::Seconds() + McpLook::BuildWaitSeconds, bMissesSome);
    if (Pixels.Num() == 0 || bMissesSome)
    {
        Drawing.Why = bMissesSome ? TEXT("what it shows was still being built after two minutes") : TEXT("the editor drew nothing");
    }
    else if (!McpLook::WriteCapture(Drawing.Folder / FString::Printf(TEXT("%02d"), At + 1), Pixels, View.Size, McpLook::ESource::Ldr, File, Error))
    {
        Drawing.Why = Error;
    }
    else
    {
        Drawing.Files.Add(File);
        Drawing.Names.Add(Views[At].Name);
        Drawing.Places.Emplace(View.Location, View.Rotation);
        McpLook::RequestFrameSky(At + 1 < Views.Num()); // the next one is lit by the sky of the frame it is drawn in
    }
}

void Answer(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket, int32 Asked, const FDrawing& Drawing)
{
    const TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    FString Message = FString::Printf(TEXT("No picture was drawn: %s."), *Drawing.Why);
    FString Code = TEXT("CAPTURE_FAILED");
    const FString Box = GetJsonStringField(Drawing.Payload, TEXT("resolution")).TrimStartAndEnd();
    if (Drawing.Files.Num() == 0 || !McpSystemControlHandlers::MakePictureSheet(Drawing.Files, Box, Result, Message, Code, Drawing.Names))
    {
        Bridge.SendAutomationError(Socket, RequestId, Message, Code);
        return;
    }
    const auto Tenths = [](double X, double Y, double Z) { return FVector(McpRoundTo(X, 10.0), McpRoundTo(Y, 10.0), McpRoundTo(Z, 10.0)); };
    for (const TSharedPtr<FJsonValue>& Each : Result->GetArrayField(TEXT("pictures")))
    {
        const TSharedPtr<FJsonObject> Row = Each->AsObject();
        const int32 At = Row->GetIntegerField(TEXT("number")) - 1;
        const FVector From = Drawing.Places[At].Key;
        const FRotator To = Drawing.Places[At].Value;
        const FVector Turn = Tenths(To.Pitch, To.Yaw, To.Roll);
        if (!Drawing.Names[At].IsEmpty())
        {
            Row->SetStringField(TEXT("name"), Drawing.Names[At]);
        }
        Row->SetObjectField(TEXT("location"), McpHandlerUtils::VectorToJson(Tenths(From.X, From.Y, From.Z)));
        Row->SetObjectField(TEXT("rotation"), McpHandlerUtils::RotatorToJson(FRotator(Turn.X, Turn.Y, Turn.Z)));
        Row->RemoveField(TEXT("width")); // the sheet's own stand beside the list
        Row->RemoveField(TEXT("height"));
    }
    if (!Drawing.Why.IsEmpty())
    {
        McpHandlerUtils::AppendWarning(Result, FString::Printf(TEXT("Only the first %d of %d pictures were drawn: %s."), Drawing.Files.Num(), Asked, *Drawing.Why));
    }
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    Bridge.SendAutomationResponse(Socket, RequestId, true, Message, Result);
}
} // namespace ViewSheet

bool HandleInspectCaptureViewsAction(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                                     TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const auto Refuse = [&](const FString& Why, const FString& Code)
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    };
    if (McpHandlerUtils::IsPlaySessionRunning() && !GEditor->bIsSimulatingInEditor)
    {
        return Refuse(TEXT("capture_views draws the level being edited; stop Play In Editor first (Simulate is fine)."), TEXT("PIE_ACTIVE"));
    }
    UWorld* const World = McpLook::LookWorld();
    TArray<FMcpPlacedView> Views;
    FString Code, Error;
    FIntPoint Fitted;
    if (!McpReadPlacedViews(World, Payload, Views, Code, Error))
    {
        return Refuse(Error + TEXT("."), Code);
    }
    const FString Box = GetJsonStringField(Payload, TEXT("resolution")).TrimStartAndEnd();
    if (!Box.IsEmpty() && !FitInsideResolutionForMcp(Box, FIntPoint(16, 9), Fitted, Error))
    {
        return Refuse(Error, TEXT("INVALID_ARGUMENT")); // before anything is drawn for it
    }
    if (McpLook::RefuseNoRender(Bridge, RequestId, Socket))
    {
        return true;
    }
    const TSharedRef<ViewSheet::FDrawing> Drawing = MakeShared<ViewSheet::FDrawing>();
    Drawing->Payload = Payload;
    Drawing->Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Captures") / (TEXT("Views_") + FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S_%s"))));
    // A turn for each picture, with no asset to load: a level that is heavy to draw holds the editor for one of them at a time.
    TArray<FSoftObjectPath> Turns;
    Turns.SetNum(Views.Num());
    McpVisitAssets(Bridge, RequestId, TEXT("inspect capture_views"), Socket, MoveTemp(Turns),
        [Drawing, World = TWeakObjectPtr<UWorld>(World)](int32 At, UObject*) { ViewSheet::Draw(World.Get(), At, *Drawing); },
        [Drawing, RequestId, Socket, Asked = Views.Num()](UEngineWireSubsystem& Self) { ViewSheet::Answer(Self, RequestId, Socket, Asked, *Drawing); },
        ViewSheet::FirstSeconds, nullptr, TEXT("pictures"));
    return true;
}
} // namespace McpInspectHandlers
