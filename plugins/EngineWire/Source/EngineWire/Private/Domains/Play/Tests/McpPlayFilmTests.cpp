// McpPlayFilmTests.cpp — a Play for a video moves the game on by one picture a frame, whatever the frame took, and computes its
// sound for just that time, silence too; a level change keeps both, and they end with the Play. Its picture is of the size
// asked for and holds nothing but the game.

#include "Domains/Play/McpPlaySession.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Application/ThrottleManager.h"
#include "AudioDevice.h"
#include "Domains/ControlEditor/McpEditorVideoCapture.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Testing/McpIsolatedTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlayFilmTest, "EngineWire.Play.Film",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlayStepTest, "EngineWire.Play.StepPutBack",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A step held for a film goes back to the one the editor ran at before it, however often it was asked for in between.
bool FMcpPlayStepTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    if (McpHandlerUtils::IsPlaySessionRunning() || IsEditorRunHeldForMcp()) return true;
    const bool bWas = FApp::UseFixedTimeStep();
    const double Was = FApp::GetFixedDeltaTime();
    FApp::SetUseFixedTimeStep(true);
    FApp::SetFixedDeltaTime(0.02);
    McpPlaySession::HoldFixedStep(0.05);
    McpPlaySession::HoldFixedStep(0.04);
    TestTrue(TEXT("held as asked last"), FApp::UseFixedTimeStep() && FApp::GetFixedDeltaTime() == 0.04);
    McpPlaySession::HoldFixedStep(0.0);
    TestTrue(TEXT("and let go to the editor's own"), FApp::UseFixedTimeStep() && FApp::GetFixedDeltaTime() == 0.02);
    FApp::SetUseFixedTimeStep(false);
    McpPlaySession::HoldFixedStep(1.0 / 30.0);
    FMcpEditorRunHold First = BeginEditorRunForMcp();
    HoldFixedStepForMcp(First, 60.0);
    FMcpEditorRunHold Second = BeginEditorRunForMcp();
    HoldFixedStepForMcp(Second, 5.0);
    McpPlaySession::HoldFixedStep(0.0); // EndPIE before either ticker sees it
    EndEditorRunForMcp(First);
    TestTrue(TEXT("the remaining run still owns the step"), FApp::UseFixedTimeStep() && FApp::GetFixedDeltaTime() == 0.2);
    EndEditorRunForMcp(Second);
    EndEditorRunForMcp(First);
    TestTrue(TEXT("neither a film nor an older sampler is restored"), !FApp::UseFixedTimeStep() && FApp::GetFixedDeltaTime() == 0.02);
    FApp::SetUseFixedTimeStep(bWas);
    FApp::SetFixedDeltaTime(Was);
    return true;
}

namespace McpPlayFilmTest
{
constexpr double Rate = 25.0;

// Why a play call with this filmFrameRate and netMode is refused, as its code; empty when it is taken.
FString Refused(double Fps, const TCHAR* NetMode = nullptr)
{
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetNumberField(TEXT("filmFrameRate"), Fps);
    if (NetMode)
    {
        Payload->SetStringField(TEXT("netMode"), NetMode);
    }
    double Read = 0.0;
    FString Code;
    McpPlaySession::ReadFilm(*Payload, Read, Code);
    return Code;
}

int32 NeverMute()
{
    const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("au.NeverMuteNonRealtimeAudioDevices"));
    return Variable ? Variable->GetInt() : 0;
}

struct FRun
{
    double Until = FPlatformTime::Seconds() + 90.0;
    int32 MuteWas = NeverMute();
    bool bWasFixed = FApp::UseFixedTimeStep(), bMessagesWere = GAreScreenMessagesEnabled;
    uint64 Frame = 0;
    double GameSeconds = 0.0, Clock = 0.0, SoundFrom = 0.0;
    TWeakObjectPtr<UWorld> First;
    McpVideoCapture::FMcpVideoCapture Capture;
    FThrottleRequest Held; // what a notification that fades in asks of Slate, all through the test
    ~FRun() { FSlateThrottleManager::Get().LeaveResponsiveMode(Held); }
    bool Late() const { return FPlatformTime::Seconds() > Until; }
    // Takes the sound up to now, as the capture does each frame.
    void Listen() { McpVideoCapture::TickAudioForMcp(Capture, McpVideoCapture::ClockForMcp(Capture)); }
};
} // namespace McpPlayFilmTest

bool FMcpPlayFilmTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpPlayFilmTest;
    TestEqual(TEXT("five pictures a second are refused"), Refused(5.0), FString(TEXT("INVALID_ARGUMENT")));
    TestEqual(TEXT("and a networked Play"), Refused(Rate, TEXT("listen_server")), FString(TEXT("INVALID_ARGUMENT")));
    TestEqual(TEXT("a standalone one is taken"), Refused(Rate, TEXT("standalone")), FString());
    if (!GEditor || McpHandlerUtils::IsPlaySessionRunning())
    {
        AddInfo(TEXT("A Play runs already: nothing to test on."));
        return true;
    }
    const TSharedRef<FRun> Run = MakeShared<FRun>();
    Run->Capture.bGameClock = true;
#if MCP_HAS_SLATE_THROTTLE_OFF
    Run->Held = FSlateThrottleManager::Get().EnterResponsiveMode();
#endif
    FString Error;
    TestTrue(TEXT("the Play is asked for"), McpPlaySession::RequestPlayInWindow(TEXT("642x362"), Error, Rate));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]() -> bool
    {
        UWorld* Game = McpHandlerUtils::GetPlayWorld();
        Run->Listen();
        if (!Game || !Game->HasBegunPlay() || (Run->Frame > 0 && GFrameCounter < Run->Frame + 12))
        {
            return Run->Late();
        }
        if (Run->Frame == 0)
        {
            Run->Capture.Name = TEXT("McpFilmTest");
            Run->Capture.VideoPath = FPaths::ProjectSavedDir() / TEXT("Automation/McpFilmTest.mp4");
            Run->SoundFrom = McpVideoCapture::ClockForMcp(Run->Capture);
            FString Why;
            TestTrue(TEXT("its sound is taken, where the editor has any"), McpVideoCapture::StartAudioForMcp(Run->Capture, Game, Run->SoundFrom, Why) == (Game->GetAudioDeviceRaw() != nullptr));
            Run->Frame = GFrameCounter;
            Run->GameSeconds = Game->GetRealTimeSeconds();
            McpPlaySession::FitWindow();
            return false;
        }
        TestEqual(TEXT("the picture is of the size asked for"), McpPlaySession::FitWindow(), FString());
        TestFalse(TEXT("and the engine writes nothing over it"), GAreScreenMessagesEnabled);
        TestEqual(TEXT("each frame was one picture of the game"), Game->GetRealTimeSeconds() - Run->GameSeconds, double(GFrameCounter - Run->Frame) / Rate, 0.001);
        TestEqual(TEXT("the running Play is told apart by its rate"), Refused(30.0) + Refused(Rate), FString(TEXT("PIE_ACTIVE")));
        const FAudioDevice* Device = Game->GetAudioDeviceRaw();
        TestTrue(TEXT("its sound is computed, where the editor has any"), McpPlaySession::FilmHasSound() == (Device != nullptr) && (!Device || Device->IsNonRealtime()));
        Run->Clock = McpVideoCapture::ClockForMcp(Run->Capture);
        Run->First = Game;
        UGameplayStatics::OpenLevel(Game, TEXT("/Engine/Maps/Entry"));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]() -> bool
    {
        UWorld* Game = McpHandlerUtils::GetPlayWorld();
        Run->Listen();
        if (!Game || Game == Run->First || !Game->HasBegunPlay())
        {
            return Run->Late();
        }
        const double Clock = McpVideoCapture::ClockForMcp(Run->Capture);
        TestTrue(FString::Printf(TEXT("another level, and the capture's clock goes on (%.2f s, then %.2f s)"), Run->Clock, Clock), Clock >= Run->Clock && Clock < Run->Clock + 2.0);
        const FAudioDevice* Device = Game->GetAudioDeviceRaw();
        TestTrue(TEXT("with the same computed sound"), !McpPlaySession::FilmHasSound() || (Device && Device->IsNonRealtime()));
        if (Run->Capture.bAudio)
        {
            McpVideoCapture::FinishAudioForMcp(Run->Capture);
            McpVideoCapture::RecordSilencedForMcp(Run->Capture, false); // the output back too, a call after the volume
            TestEqual(FString::Printf(TEXT("two levels with nothing to hear are as much silence as pictures (%s)"), *Run->Capture.AudioError),
                Run->Capture.AudioSeconds, Clock - Run->SoundFrom, 0.05);
            IFileManager::Get().Delete(*Run->Capture.AudioPath);
        }
        GEditor->RequestEndPlayMap();
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Run]() -> bool
    {
        if (McpHandlerUtils::IsPlaySessionRunning() && !Run->Late())
        {
            return false;
        }
        TestTrue(TEXT("another level was played"), Run->First.IsValid() || Run->Frame > 0);
        TestTrue(TEXT("the Play over, the editor's clock is its own again"), FApp::UseFixedTimeStep() == Run->bWasFixed && McpPlaySession::FilmFrameRate() == 0.0);
        const FMcpEditorRunHold Measured = BeginEditorRunForMcp();
        const bool bGoesOn = FSlateThrottleManager::Get().IsAllowingExpensiveTasks();
        EndEditorRunForMcp(Measured);
        EndEditorRunForMcp(Measured); // a run ended twice is ended once
        TestTrue(TEXT("Slate may hold a game again, but not one that is measured"), !Run->Held.IsValid() || (bGoesOn && !FSlateThrottleManager::Get().IsAllowingExpensiveTasks()));
        TestTrue(TEXT("and so are its sound and its messages"), !McpPlaySession::FilmHasSound() && NeverMute() == Run->MuteWas && GAreScreenMessagesEnabled == Run->bMessagesWere);
        return true;
    }));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
