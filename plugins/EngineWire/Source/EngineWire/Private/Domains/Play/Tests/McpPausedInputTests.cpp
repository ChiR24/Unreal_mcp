// McpPausedInputTests.cpp — a key pressed while a call holds the game paused waits for the next stepped frame: the frames the
// editor draws meanwhile do not use it up, the stepped one finds it just pressed, and the one after finds it held. Resuming
// gives the player back the tick through a pause that a game's own pause menu needs.

#include "Domains/Play/McpPlaySession.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Domains/ControlEditor/McpEditorSupport.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPausedInputTest, "EngineWire.Play.PausedInput",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
constexpr uint64 IdleFrames = 4; // drawn under the pause, each of which used the press up before

APlayerController* PausedInputPlayer()
{
    UWorld* World = McpHandlerUtils::GetPlayWorld();
    return World && World->HasBegunPlay() ? World->GetFirstPlayerController() : nullptr;
}

bool PausedInputKey(const TCHAR* Type)
{
    bool bOk = false, bRouted = false, bPIE = false, bSlate = false;
    FString Message;
    SimulateEditorInputForMcp(Type, TEXT("K"), MakeShared<FJsonObject>(), bOk, bRouted, bPIE, bSlate, Message, EMcpKeyTarget::Game);
    return bOk && bRouted;
}
} // namespace

bool FMcpPausedInputTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        AddError(TEXT("a Play session runs already; this test starts and ends its own"));
        return false;
    }
    McpPlaySession::RequestPlay();
    const double Until = FPlatformTime::Seconds() + 60.0;
    // Each stage acts once and then waits IdleFrames; a stage that needs the game ends the test when it is gone.
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Until, Stage = 0, Frame = uint64(0)]() mutable -> bool
    {
        APlayerController* Player = PausedInputPlayer();
        if (Stage == 0 && !Player && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        if (!Player)
        {
            AddError(TEXT("Play has no player"));
            return true;
        }
        if (GFrameCounter < Frame)
        {
            return false;
        }
        Frame = GFrameCounter + IdleFrames;
        UWorld& World = *Player->GetWorld();
        const bool bNew = Player->WasInputKeyJustPressed(EKeys::K);
        switch (Stage++)
        {
        case 0:
            TestTrue(TEXT("a player ticks through a pause"), Player->PrimaryActorTick.bTickEvenWhenPaused);
            McpPlaySession::PauseByCall(World);
            return false;
        case 1:
            TestTrue(TEXT("the key goes to the game"), PausedInputKey(TEXT("key_down")));
            return false;
        case 2:
            TestFalse(TEXT("no frame under the pause takes it"), bNew);
            McpPlaySession::StepByCall(World);
            return false;
        case 3:
            TestTrue(TEXT("the stepped frame ran, and the pause is back"), World.bDebugPauseExecution);
            TestTrue(TEXT("the key was new to it"), bNew);
            McpPlaySession::StepByCall(World);
            return false;
        case 4:
            TestFalse(TEXT("and to it alone"), bNew);
            TestTrue(TEXT("the key is held on"), Player->IsInputKeyDown(EKeys::K));
            PausedInputKey(TEXT("key_up"));
            World.bDebugPauseExecution = false;
            return false;
        default:
            TestTrue(TEXT("resumed, the player ticks through a pause again"), Player->PrimaryActorTick.bTickEvenWhenPaused);
            GEditor->RequestEndPlayMap();
            return true;
        }
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Until]() { return !McpHandlerUtils::IsPlaySessionRunning() || FPlatformTime::Seconds() > Until; }));
    return true;
}
#endif
