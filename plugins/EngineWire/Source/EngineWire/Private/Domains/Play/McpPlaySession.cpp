#include "Domains/Play/McpPlaySession.h"

#include "Domains/Log/McpLogHistory.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "IAssetViewport.h"
#include "LevelEditor.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Framework/Docking/TabManager.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "UObject/Package.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

namespace McpPlaySession
{
namespace
{
// The session's game instance, not its world: a level change inside the session (a restart, an OpenLevel) makes a new
// world, while the game instance lives from Play's start to its end.
TWeakObjectPtr<UGameInstance> GStarted;
double GPlayLogSince = -1.0;
FDelegateHandle GPreBeginPie;
}

void WatchSessions()
{
    if (!GPreBeginPie.IsValid())
    {
        GPreBeginPie = FEditorDelegates::PreBeginPIE.AddLambda([](bool) { GPlayLogSince = FMcpLogHistory::Now(); });
    }
}

void UnwatchSessions()
{
    FEditorDelegates::PreBeginPIE.Remove(GPreBeginPie);
    GPreBeginPie.Reset();
}

double PlayLogSince()
{
    return GEditor && GEditor->PlayWorld ? GPlayLogSince : -1.0;
}

static void RequestPlayWith(ULevelEditorPlaySettings* Settings)
{
    FRequestPlaySessionParams Params;
    Params.WorldType = EPlaySessionWorldType::PlayInEditor;
    Params.EditorPlaySettings = Settings;
    if (FLevelEditorModule* LevelEditor = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor")))
    {
        const TSharedPtr<IAssetViewport> Viewport = LevelEditor->GetFirstActiveViewport();
        if (Viewport.IsValid())
        {
            Params.DestinationSlateViewport = Viewport;
        }
    }
    GEditor->RequestPlaySession(Params);
}

void RequestPlay()
{
    RequestPlayWith(GetMutableDefault<ULevelEditorPlaySettings>());
}

void RequestNetworkedPlay(const FString& NetMode, int32 Clients, bool bSeparateProcesses)
{
    // RequestPlaySession copies the settings it is given, so this copy only has to live until then.
    ULevelEditorPlaySettings* Settings = DuplicateObject(GetMutableDefault<ULevelEditorPlaySettings>(), GetTransientPackage());
    Settings->SetPlayNetMode(NetMode == TEXT("client") ? EPlayNetMode::PIE_Client : EPlayNetMode::PIE_ListenServer);
    Settings->SetPlayNumberOfClients(FMath::Clamp(Clients, 1, 4));
    Settings->SetRunUnderOneProcess(!bSeparateProcesses);
    // A client in its own process is the editor run as a game: one that renders nothing renders nothing there either,
    // and nobody answers a dialog it opens. With no display it has no vsync either and runs as fast as it can (600 fps
    // here), sending a move every frame, so its saved moves overflow within a round trip: cap it as a display would.
    if (bSeparateProcesses && !FApp::CanEverRender())
    {
        Settings->AdditionalLaunchParameters = (Settings->AdditionalLaunchParameters + TEXT(" -nullrhi -unattended -ExecCmds=\"t.MaxFPS 60\"")).TrimStart();
    }
    if (!bSeparateProcesses)
    {
        RequestPlayWith(Settings);
        return;
    }
    // Before it launches another process the engine asks to save every dirty package, engine content too: a usage flag
    // the engine sets on its own material in memory (Nanite, a skeletal mesh) dirties it. Engine content is never saved
    // (save_all skips it), so that question could never be answered and no session with other processes started again.
    // It is left out as the save dialog leaves out a package unticked there: clean while the engine saves, dirty again
    // after, so the editor still knows it differs from disk. The other processes load it as it is on disk.
    TArray<UPackage*> EngineDirty = DirtyEngineContent();
    for (UPackage* Package : EngineDirty)
    {
        Package->SetDirtyFlag(false);
    }
    RequestPlayWith(Settings);
    GEditor->StartQueuedPlaySessionRequest();
    for (UPackage* Package : EngineDirty)
    {
        Package->SetDirtyFlag(true);
    }
}

TArray<UPackage*> DirtyEngineContent()
{
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    FEditorFileUtils::GetDirtyContentPackages(Dirty);
    return Dirty.FilterByPredicate([](const UPackage* Package)
    {
        return Package && McpSafeOperations::IsEngineContentPackage(Package->GetName());
    });
}

TArray<FString> DirtyEngineContentNames()
{
    TArray<FString> Names;
    for (const UPackage* Package : DirtyEngineContent())
    {
        Names.Add(Package->GetName());
    }
    return Names;
}

void NoteEngineContentNotSaved(const TSharedPtr<FJsonObject>& Answer, const TArray<FString>& Names)
{
    if (Names.Num() == 0)
    {
        return;
    }
    TArray<TSharedPtr<FJsonValue>> Values;
    for (const FString& Name : Names)
    {
        Values.Add(MakeShared<FJsonValueString>(Name));
    }
    Answer->SetArrayField(TEXT("engineContentNotSaved"), Values);
    McpHandlerUtils::AppendWarning(Answer, FString::Printf(TEXT("%d engine content package(s) changed in memory were not saved (engine content never is): the other processes load them as they are on disk."), Names.Num()));
}

void NoteMinimizedEditor(const TSharedPtr<FJsonObject>& Answer)
{
    // A minimized editor paints no widget, so a title screen that clears itself on a timer stood still and
    // the game it paused looked hung. Physics steps at most MaxPhysicsDeltaTime (1/30 s) a frame, so at 3 fps it
    // runs a tenth as fast as the game clock: a crate fell off the platform that moved out from under it.
    const TSharedPtr<SWindow> Root = FGlobalTabmanager::Get()->GetRootWindow();
    if (Root.IsValid() && Root->IsWindowMinimized())
    {
        McpHandlerUtils::AppendWarning(Answer, TEXT(
            "The editor window is minimized: the game runs at about 3 fps, physics at a tenth of the game clock (a body "
            "falls off a platform that moves out from under it) and no widget is painted, so a title screen that clears "
            "itself on a timer stands still and a game it paused stays paused. Restore it (control_editor "
            "configure_editor setting window) before testing physics or timing, or lift such a pause with resume unpauseGame."));
    }
}

TSharedPtr<FJsonObject> UnsavedForSeparateProcesses()
{
    // What UEditorEngine::SaveMapsForPlaySession saves before it launches another process: a never saved level and
    // every dirty map and content package but engine content (RequestNetworkedPlay leaves that out). Left to it, it
    // asks in a dialog, and a dialog nobody answers cancels Play.
    TArray<FString> Names;
    if (GWorld && FEditorFileUtils::GetFilename(GWorld).IsEmpty())
    {
        Names.Add(GWorld->GetOutermost()->GetName() + TEXT(" (never saved)"));
    }
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    FEditorFileUtils::GetDirtyContentPackages(Dirty);
    for (const UPackage* Package : Dirty)
    {
        if (Package && !McpSafeOperations::IsEngineContentPackage(Package->GetName()))
        {
            Names.AddUnique(Package->GetName());
        }
    }
    if (Names.Num() == 0)
    {
        return nullptr;
    }
    TSharedPtr<FJsonObject> Details = McpHandlerUtils::CreateResultObject();
    TArray<TSharedPtr<FJsonValue>> Listed;
    for (int32 Index = 0; Index < FMath::Min(Names.Num(), 20); ++Index)
    {
        Listed.Add(MakeShared<FJsonValueString>(Names[Index]));
    }
    Details->SetArrayField(TEXT("unsavedPackages"), Listed);
    Details->SetNumberField(TEXT("unsavedCount"), Names.Num());
    return Details;
}

int32 RemotePlayers(const UWorld& Server)
{
    int32 Count = 0;
    for (FConstPlayerControllerIterator It = Server.GetPlayerControllerIterator(); It; ++It)
    {
        const APlayerController* Player = It->Get();
        Count += Player && !Player->IsLocalController() && Player->GetPawn() ? 1 : 0;
    }
    return Count;
}

TArray<UWorld*> ClientWorlds()
{
    TArray<UWorld*> Worlds;
    for (const FWorldContext& Context : GEngine ? GEngine->GetWorldContexts() : TIndirectArray<FWorldContext>())
    {
        UWorld* World = Context.World();
        if (Context.WorldType == EWorldType::PIE && World && World->GetNetMode() == NM_Client)
        {
            Worlds.Add(World);
        }
    }
    return Worlds;
}

bool RequestPlayInWindow(const FString& WindowSize, FString& OutError)
{
    if (WindowSize.IsEmpty())
    {
        RequestPlay();
        return true;
    }
    FString W, H;
    const int32 Width = WindowSize.Split(TEXT("x"), &W, &H, ESearchCase::IgnoreCase) && W.IsNumeric() ? FCString::Atoi(*W) : 0;
    const int32 Height = H.IsNumeric() ? FCString::Atoi(*H) : 0;
    if (Width < 64 || Height < 64 || Width > 7680 || Height > 7680)
    {
        OutError = FString::Printf(TEXT("windowSize '%s' is not WxH with 64 to 7680 a side (\"1920x1080\")."), *WindowSize);
        return false;
    }
    // A copy of the user's play settings with only the window changed: their own preferences are left as they were.
    // RequestPlaySession copies the settings it is given, so this copy only has to live until then.
    ULevelEditorPlaySettings* Settings = DuplicateObject(GetDefault<ULevelEditorPlaySettings>(), GetTransientPackage());
    Settings->NewWindowWidth = Width;
    Settings->NewWindowHeight = Height;
    Settings->CenterNewWindow = true;
    Settings->LastExecutedPlayModeType = PlayMode_InEditorFloating;
    FRequestPlaySessionParams Params;
    Params.WorldType = EPlaySessionWorldType::PlayInEditor;
    Params.EditorPlaySettings = Settings; // no DestinationSlateViewport: the session opens its own window
    GEditor->RequestPlaySession(Params);
    return true;
}

void NoteStarted(UWorld* PlayWorld)
{
    GStarted = PlayWorld ? PlayWorld->GetGameInstance() : nullptr;
}

bool StartedByMcp(const UWorld* PlayWorld)
{
    return PlayWorld && PlayWorld->GetGameInstance() && GStarted.Get() == PlayWorld->GetGameInstance();
}

APawn* ResolvePawn(UWorld* World, const FString& Name)
{
    if (!Name.IsEmpty())
    {
        return Cast<APawn>(FindActorByNameInWorldForMcp(World, Name, false));
    }
    const APlayerController* Player = World->GetFirstPlayerController();
    return Player ? Player->GetPawn() : nullptr;
}

bool ParseAssertions(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, TArray<TSharedPtr<McpPratt::FNode>>& Roots,
                     TArray<FString>& Texts, FString& OutError)
{
    constexpr int32 MaxAssertions = 16;
    for (const FString& Text : McpHandlerUtils::GetStringArrayField(Payload, Field))
    {
        TSharedPtr<McpPratt::FNode> Root;
        FString Why;
        if (Roots.Num() >= MaxAssertions || !McpPratt::Parse(Text, Root, Why))
        {
            OutError = Roots.Num() >= MaxAssertions ? FString::Printf(TEXT("%s takes %d assertions at most."), Field, MaxAssertions)
                                                    : FString::Printf(TEXT("%s '%s': %s"), Field, *Text, *Why);
            return false;
        }
        Roots.Add(Root);
        Texts.Add(Text);
    }
    return true;
}
} // namespace McpPlaySession
