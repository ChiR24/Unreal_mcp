#include "Domains/Play/Through/McpPlayThroughRun.h"

#include "Domains/ControlActor/Motion/McpMotionPoints.h"
#include "Domains/ControlEditor/Input/McpEditorWidgetList.h"
#include "Domains/Log/McpScriptErrors.h"
#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Domains/Ui/McpUiScreenshotSupport.h"
#include "Components/TextRenderComponent.h"
#include "Engine/GameViewportClient.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "UObject/UObjectIterator.h"

namespace McpPlayThrough
{
namespace ReportParts
{
constexpr int32 MaxScreens = 5; // widgets named at a stop, and texts of each
constexpr int32 MaxSaid = 12;   // texts told that came up during one
constexpr double ReadCm = 3000.0; // a sign in the level farther away than this is not for him

TArray<TSharedPtr<FJsonValue>> LiveWidgets()
{
    const TSharedPtr<FJsonObject> Listed = MakeShared<FJsonObject>();
    FString Unused;
    ListLiveWidgetsForMcp(Listed, Unused);
    const TArray<TSharedPtr<FJsonValue>>* Widgets = nullptr;
    return Listed->TryGetArrayField(TEXT("widgets"), Widgets) && Widgets ? *Widgets : TArray<TSharedPtr<FJsonValue>>();
}

// Every text the player can read now: the widgets', and the signs that stand around him.
TArray<FString> TextsAround(const FRun& Run)
{
    TArray<FString> Out;
    for (const TSharedPtr<FJsonValue>& Each : LiveWidgets())
    {
        Out.Append(McpHandlerUtils::GetStringArrayField(Each->AsObject(), TEXT("texts")));
    }
    for (TObjectIterator<UTextRenderComponent> It; It; ++It)
    {
        if (It->IsRegistered() && It->GetWorld() == Run.World.Get() && It->IsVisible() && It->GetOwner() && !It->GetOwner()->IsHidden() &&
            McpCapabilityPrincipal::ActiveRequestPermitsObject(It->GetOwner()) && FVector::Dist(It->GetComponentLocation(), Run.Where) < ReadCm)
        {
            Out.Add(It->Text.ToString());
        }
    }
    return Out;
}

void TakePicture(FRun& Run, FJsonObject& Row)
{
    if (!Run.NoPicture.IsEmpty() || !Run.World.IsValid() || Run.World.Get() != McpHandlerUtils::GetPlayWorld() ||
        !Run.Session.IsValid() || Run.World->GetGameInstance() != Run.Session.Get())
    {
        return;
    }
    UGameViewportClient* Client = Run.World->GetGameViewport();
    const TSharedPtr<FJsonObject> Size = MakeShared<FJsonObject>();
    Size->SetStringField(TEXT("resolution"), TEXT("1280x720"));
    TArray<uint8> Png;
    FIntPoint Captured, Target;
    FString Error(TEXT("the game has no picture of its own")), Code;
    if (!FApp::CanEverRender())
    {
        Run.NoPicture = TEXT("this editor does not render (-nullrhi)");
        return;
    }
    const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Screenshots/WindowsEditor") /
                                                           FString::Printf(TEXT("%s_%02d.png"), *Run.PictureName, Run.Pictures.Num() + 1));
    if (Client && McpUiHandlers::CaptureGameViewWithUiForMcp(Client, Size, Png, Captured, Target, Error, Code) && McpWriteProjectFile(File, Png, Error))
    {
        Run.Pictures.Add(File);
        Row.SetNumberField(TEXT("picture"), Run.Pictures.Num());
        return;
    }
    Row.SetStringField(TEXT("noPicture"), Error); // this one: a window on its way back has none for a moment
}
} // namespace ReportParts

void LookAround(FRun& Run)
{
    using namespace ReportParts;
    const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
    Run.Seen.Add(Row);
    const FString Against = Run.Pawn.IsValid() ? McpStandsAgainst(*Run.Pawn) : FString();
    if (!Against.IsEmpty())
    {
        Row->SetStringField(TEXT("against"), Against);
    }
    Run.Known.Reset();
    NewTexts(TextsAround(Run), Run.Known);
    TArray<FString> Screen;
    for (const TSharedPtr<FJsonValue>& Each : LiveWidgets())
    {
        TArray<FString> Texts = McpHandlerUtils::GetStringArrayField(Each->AsObject(), TEXT("texts"));
        if (Screen.Num() < MaxScreens && (Texts.Num() > 0 || GetJsonBoolField(Each->AsObject(), TEXT("inViewport"))))
        {
            Texts.SetNum(FMath::Min(Texts.Num(), MaxScreens));
            Screen.Add(GetJsonStringField(Each->AsObject(), TEXT("userWidget")) + (Texts.Num() > 0 ? TEXT(": ") : TEXT("")) + FString::Join(Texts, TEXT(" | ")));
        }
    }
    if (Screen.Num() > 0)
    {
        Row->SetArrayField(TEXT("onScreen"), McpHandlerUtils::ToJsonStringArray(Screen));
    }
    TakePicture(Run, *Row);
}

void LookAgain(FRun& Run)
{
    const TArray<FString> New = NewTexts(ReportParts::TextsAround(Run), Run.Known);
    if (New.Num() == 0 || Run.Seen.Num() == 0)
    {
        return;
    }
    Run.NewAt = Run.Clock;
    TArray<FString> Said = McpHandlerUtils::GetStringArrayField(Run.Seen.Last(), TEXT("saidMeanwhile"));
    Said.Append(New.GetData(), FMath::Min(New.Num(), FMath::Max(0, ReportParts::MaxSaid - Said.Num())));
    Run.Seen.Last()->SetArrayField(TEXT("saidMeanwhile"), McpHandlerUtils::ToJsonStringArray(Said));
}

void TellStop(const FStop& Stop, FJsonObject& Row)
{
    Row.SetStringField(TEXT("kind"), Stop.Kind());
    Row.SetStringField(TEXT("level"), Stop.Level);
    Row.SetArrayField(TEXT("where"), McpHandlerUtils::RoundedVectorToJsonArray(Stop.Where, 1.0));
    Row.SetNumberField(TEXT("atSeconds"), McpRoundTo(Stop.At, 10.0));
    Row.SetNumberField(TEXT("seconds"), McpRoundTo(Stop.Seconds, 10.0));
    Row.SetBoolField(TEXT("wentOn"), Stop.bWentOn);
    if (Stop.PutBack > 0)
    {
        Row.SetNumberField(TEXT("putBack"), Stop.PutBack);
    }
}

TSharedPtr<FJsonObject> Tell(FRun& Run, const FString& Ended, FString& OutMessage, TArray<FString>& OutWarnings)
{
    const TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
    if (!Run.Progress.IsStopped() && (Ended == TEXT("seconds") || Ended == TEXT("real_time")))
    {
        const TSharedRef<FJsonObject> Last = MakeShared<FJsonObject>();
        ReportParts::TakePicture(Run, *Last); // where it ended, which is no stop
        if (Last->HasField(TEXT("picture")))
        {
            Data->SetNumberField(TEXT("endPicture"), Run.Pictures.Num());
        }
    }
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 Index = 0; Index < Run.Progress.Stops.Num(); ++Index)
    {
        const FStop& Stop = Run.Progress.Stops[Index];
        const TSharedRef<FJsonObject> Row = Run.Seen.IsValidIndex(Index) ? Run.Seen[Index] : MakeShared<FJsonObject>();
        TellStop(Stop, *Row);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    TArray<FString> Unused;
    const TArray<FString> Errors = FMcpScriptErrors::Get().LinesSince(Run.LogSince, Unused);
    Data->SetStringField(TEXT("ended"), Ended);
    Data->SetBoolField(TEXT("gotOn"), Ended == TEXT("seconds") && !Run.Progress.IsStopped());
    Data->SetNumberField(TEXT("playedSeconds"), McpRoundTo(Run.Clock, 10.0));
    Data->SetArrayField(TEXT("stops"), Rows);
    Data->SetNumberField(TEXT("putBack"), Run.Progress.PutBack);
    Data->SetArrayField(TEXT("levels"), Run.Levels);
    Data->SetArrayField(TEXT("end"), McpHandlerUtils::RoundedVectorToJsonArray(Run.Where, 1.0));
    Data->SetArrayField(TEXT("path"), Run.Path);
    if (Errors.Num() > 0)
    {
        Data->SetArrayField(TEXT("scriptErrors"), McpHandlerUtils::ToJsonStringArray(TArray<FString>(Errors.GetData(), FMath::Min(8, Errors.Num()))));
    }
    if (const FString Unread = Run.Texts.Tell(*Data); !Unread.IsEmpty())
    {
        OutWarnings.Add(Unread);
    }
    if (Run.Pictures.Num() > 0)
    {
        FString Said, Code;
        const TSharedPtr<FJsonObject> Sheet = MakeShared<FJsonObject>();
        if (McpSystemControlHandlers::MakePictureSheet(Run.Pictures, FString(), Sheet, Said, Code))
        {
            for (const TCHAR* Field : {TEXT("pictures"), TEXT("imageBase64"), TEXT("mimeType"), TEXT("width"), TEXT("height")})
            {
                Data->SetField(Field, Sheet->TryGetField(Field));
            }
        }
        else
        {
            TArray<TSharedPtr<FJsonValue>> Pictures;
            for (const FString& Path : Run.Pictures)
            {
                const TSharedRef<FJsonObject> Picture = MakeShared<FJsonObject>();
                Picture->SetNumberField(TEXT("number"), Pictures.Num() + 1);
                Picture->SetStringField(TEXT("path"), Path);
                Pictures.Add(MakeShared<FJsonValueObject>(Picture));
            }
            Data->SetArrayField(TEXT("pictures"), Pictures);
            OutWarnings.Add(Said);
        }
    }
    else if (!Run.NoPicture.IsEmpty() && Run.NoPicture != TEXT("-"))
    {
        OutWarnings.Add(TEXT("No pictures: ") + Run.NoPicture + TEXT("."));
    }
    for (const FKeyInUse& Key : Run.Keys)
    {
        if (!Key.bReached)
        {
            OutWarnings.Add(FString::Printf(TEXT("%s never reached the game: it has no player controller, or its viewport did not take the key."), *Key.Key));
        }
    }
    if (Ended == TEXT("real_time"))
    {
        OutWarnings.Add(TEXT("The run ended at 280 real seconds, the most a call has: call again to go on from where the player is now, or pass fps, at which a fast editor plays faster than real time."));
    }
    OutMessage = FString::Printf(TEXT("%.0f s of play: "), Run.Clock) +
        (Rows.Num() == 0 ? FString(TEXT("the player got on all the way."))
                         : FString::Printf(TEXT("%d place(s) held the player up for %g s or longer%s."), Rows.Num(), Run.Progress.StuckSeconds,
                                           Run.Progress.IsStopped() ? TEXT(", the last one to the end") : TEXT("")));
    return Data;
}
} // namespace McpPlayThrough
