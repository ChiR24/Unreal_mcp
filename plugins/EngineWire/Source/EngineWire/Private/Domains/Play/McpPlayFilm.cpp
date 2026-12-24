// McpPlayFilm.cpp — Play for a video (control_editor play with filmFrameRate): each drawn frame moves the game on by one
// picture, and the sound of just that time is computed, by an audio device of the session's own that nobody hears. A capture
// then has every picture and its sound however slowly the editor draws. At the game's own pace a busy machine drew fewer
// pictures than asked and starved the sound, and a trailer took two runs, put together by their sounds.

#include "Domains/Play/McpPlaySession.h"

#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Settings/LevelEditorPlaySettings.h"

namespace McpPlaySession
{
namespace
{
double GFilmFps = 0.0;
FAudioDeviceHandle GFilmSound; // held while the film runs: a level that ends lets go of it before the next one's world is there
int32 GNeverMuteWas = 0;
bool GMessagesWere = true;
FDelegateHandle GFilmStarted, GFilmEnded, GFilmCancelled;

// Each world's sound but the active one's is muted; a computed one is nobody's to hear, so it need not be.
IConsoleVariable* NeverMute()
{
    return IConsoleManager::Get().FindConsoleVariable(TEXT("au.NeverMuteNonRealtimeAudioDevices"));
}

// The level a running game changes to takes the device its world context names. The engine names none, and the next level's
// sound would go to the editor's own device: heard, and missing in the video.
void KeepSoundOverLevels()
{
    const UWorld* World = McpHandlerUtils::GetPlayWorld();
    FWorldContext* Context = World ? GEngine->GetWorldContextFromWorld(World) : nullptr;
    const FAudioDeviceHandle Device = World ? World->GetAudioDevice() : FAudioDeviceHandle();
    if (Context && Device.IsValid() && Device->IsNonRealtime())
    {
        Context->AudioDeviceID = Device.GetDeviceID();
        GFilmSound = Device;
    }
}

void FilmIsOver()
{
    FEditorDelegates::PostPIEStarted.Remove(GFilmStarted);
    FEditorDelegates::EndPIE.Remove(GFilmEnded);
    FEditorDelegates::CancelPIE.Remove(GFilmCancelled);
    GFilmStarted.Reset();
    GFilmEnded.Reset();
    GFilmCancelled.Reset();
    GFilmSound.Reset();
    GFilmFps = 0.0;
    GAreScreenMessagesEnabled = GMessagesWere;
    if (IConsoleVariable* Variable = NeverMute())
    {
        Variable->Set(GNeverMuteWas, ECVF_SetByConsole);
    }
}
} // namespace

void HoldFixedStep(double DeltaTime)
{
    static FDelegateHandle Ended, Cancelled;
    static bool bWasFixed = false; // the step the editor ran at before this hold, put back when it ends
    static double WasDelta = 0.0;
    const auto LetGo = []
    {
        FApp::SetUseFixedTimeStep(bWasFixed);
        FApp::SetFixedDeltaTime(WasDelta);
        FEditorDelegates::EndPIE.Remove(Ended);
        FEditorDelegates::CancelPIE.Remove(Cancelled);
        Ended.Reset();
        Cancelled.Reset();
    };
    if (DeltaTime <= 0.0)
    {
        Ended.IsValid() ? LetGo() : FApp::SetUseFixedTimeStep(false);
        return;
    }
    const bool bHeld = Ended.IsValid();
    bWasFixed = bHeld ? bWasFixed : FApp::UseFixedTimeStep();
    WasDelta = bHeld ? WasDelta : FApp::GetFixedDeltaTime();
    FApp::SetFixedDeltaTime(DeltaTime);
    FApp::SetUseFixedTimeStep(true);
    if (bHeld)
    {
        return;
    }
    Ended = FEditorDelegates::EndPIE.AddLambda([LetGo](bool) { LetGo(); });
    Cancelled = FEditorDelegates::CancelPIE.AddLambda([LetGo] { LetGo(); });
}

double FilmFrameRate()
{
    return GFilmFps;
}

bool FilmHasSound()
{
    return GFilmSound.IsValid();
}

FString ReadFilm(const FJsonObject& Payload, double& OutFps, FString& OutCode)
{
    if (!Payload.HasField(TEXT("filmFrameRate")))
    {
        return FString();
    }
    FString NetMode;
    Payload.TryGetStringField(TEXT("netMode"), NetMode);
    if (!Payload.TryGetNumberField(TEXT("filmFrameRate"), OutFps) || OutFps < 10.0 || OutFps > 60.0 || !(NetMode.IsEmpty() || NetMode == TEXT("standalone")))
    {
        OutCode = TEXT("INVALID_ARGUMENT");
        return TEXT("filmFrameRate is 10 to 60 pictures a second, of a standalone Play.");
    }
    if (McpHandlerUtils::IsPlaySessionRunning() && GFilmFps != OutFps)
    {
        OutCode = TEXT("PIE_ACTIVE");
        return TEXT("A Play runs already, and not at that filmFrameRate: its step and its sound are chosen as it begins. End it (control_editor stop), then play again.");
    }
    return FString();
}

void NoteFilm(const TSharedPtr<FJsonObject>& Answer)
{
    if (GFilmFps <= 0.0)
    {
        return;
    }
    Answer->SetNumberField(TEXT("filmFrameRate"), GFilmFps);
    if (!FilmHasSound())
    {
        McpHandlerUtils::AppendWarning(Answer, TEXT("This editor plays no sound (-nosound), so a video of this Play has none."));
    }
}

void FilmNextPlay(double Fps, ULevelEditorPlaySettings& Settings)
{
    if (GFilmFps > 0.0)
    {
        FilmIsOver(); // one asked for that never began
    }
    // The device takes the step it renders by from the frame it is made in, so the step is held from now on.
    HoldFixedStep(1.0 / Fps);
    Settings.bUseNonRealtimeAudioDevice = true;
    // The engine writes its warnings over the game (a ray tracing budget, unbuilt lighting): a red line in every picture.
    GMessagesWere = GAreScreenMessagesEnabled;
    GAreScreenMessagesEnabled = false;
    if (IConsoleVariable* Variable = NeverMute())
    {
        GNeverMuteWas = Variable->GetInt();
        Variable->Set(1, ECVF_SetByConsole);
    }
    GFilmFps = Fps;
    GFilmStarted = FEditorDelegates::PostPIEStarted.AddLambda([](bool) { KeepSoundOverLevels(); });
    GFilmEnded = FEditorDelegates::EndPIE.AddLambda([](bool) { FilmIsOver(); });
    GFilmCancelled = FEditorDelegates::CancelPIE.AddLambda([] { FilmIsOver(); });
}
} // namespace McpPlaySession
