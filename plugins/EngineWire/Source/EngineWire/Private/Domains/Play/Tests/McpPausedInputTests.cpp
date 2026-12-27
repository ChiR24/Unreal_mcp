// McpPausedInputTests.cpp — a key pressed while a call holds the game paused waits for the next stepped frame: the frames the
// editor draws meanwhile do not use it up, the stepped one finds it just pressed, and the one after finds it held. Resuming
// gives the player back the tick through a pause that a game's own pause menu needs. An input action held by a call reaches
// each stepped frame once: the value that waited and the hold's own next one added up in an action that accumulates. It ends
// with its level: the next one's clock starts at 0, and the hold went on there. A tapped key comes up on the real clock in a
// game that slowed its own to a thousandth, as a title screen does that lives on.

#include "Domains/Play/McpPlaySession.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Domains/ControlEditor/McpEditorSupport.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "EnhancedPlayerInput.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "InputAction.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSlowedTapTest, "EngineWire.Play.SlowedTap",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSlowedTapTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        AddError(TEXT("a Play session runs already; this test starts and ends its own"));
        return false;
    }
    McpPlaySession::RequestPlay();
    const double Until = FPlatformTime::Seconds() + 60.0;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Until, Tapped = 0.0, bSeen = false]() mutable -> bool
    {
        APlayerController* Player = PausedInputPlayer();
        if (Tapped == 0.0)
        {
            if (!Player)
            {
                return FPlatformTime::Seconds() > Until;
            }
            Player->GetWorldSettings()->SetTimeDilation(0.001f);
            const TSharedPtr<FJsonObject> Tap = MakeShared<FJsonObject>();
            Tap->SetStringField(TEXT("subAction"), TEXT("simulate_input"));
            Tap->SetStringField(TEXT("type"), TEXT("key_tap"));
            Tap->SetStringField(TEXT("key"), TEXT("K"));
            const FString Id = TEXT("slowed-tap-test");
            TestTrue(TEXT("a call taps the key"), McpCaptureResponse(Id, [&]
            {
                GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("control_editor"), Tap, nullptr);
            }, false).bSuccess);
            Tapped = FPlatformTime::Seconds();
            return false;
        }
        const bool bDown = Player && Player->IsInputKeyDown(EKeys::K);
        bSeen |= bDown;
        if ((bDown || !bSeen) && FPlatformTime::Seconds() < Tapped + 10.0)
        {
            return false;
        }
        TestTrue(TEXT("the game saw it go down"), bSeen);
        TestFalse(TEXT("and come up, at a tenth of a real second, not of the slowed clock's"), bDown);
        GEditor->RequestEndPlayMap();
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Until]() { return !McpHandlerUtils::IsPlaySessionRunning() || FPlatformTime::Seconds() > Until; }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPausedHoldTest, "EngineWire.Play.PausedHold",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPausedHoldTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        AddError(TEXT("a Play session runs already; this test starts and ends its own"));
        return false;
    }
    const FString Name = TEXT("IA_McpPausedHold_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const TStrongObjectPtr<UInputAction> Throttle(NewObject<UInputAction>(CreatePackage(*(TEXT("/Temp/") + Name)), *Name, RF_Public));
    Throttle->ValueType = EInputActionValueType::Axis1D;
    // Two values in one frame add up (from UE 5.3: before, the larger counts, and this test cannot tell one from two).
    if (const FProperty* Accumulation = UInputAction::StaticClass()->FindPropertyByName(TEXT("AccumulationBehavior")))
    {
        MCP_PROPERTY_IMPORT_TEXT_IN_CONTAINER(Accumulation, TEXT("Cumulative"), Throttle.Get(), Throttle.Get(), PPF_None);
    }
    McpPlaySession::RequestPlay();
    const double Until = FPlatformTime::Seconds() + 60.0;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Until, Throttle, Stage = 0, Frame = uint64(0), First = TWeakObjectPtr<UWorld>()]() mutable -> bool
    {
        APlayerController* Player = PausedInputPlayer();
        if (((Stage == 0 || Stage == 5) && !Player && FPlatformTime::Seconds() < Until) || GFrameCounter < Frame)
        {
            return false;
        }
        const UEnhancedPlayerInput* Input = Player ? Cast<UEnhancedPlayerInput>(Player->PlayerInput) : nullptr;
        if (!TestNotNull(TEXT("a player with Enhanced Input"), Input))
        {
            GEditor->RequestEndPlayMap();
            return true;
        }
        Frame = GFrameCounter + IdleFrames;
        UWorld& World = *Player->GetWorld();
        const FString Id = TEXT("paused-hold-test");
        const TSharedPtr<FJsonObject> Hold = MakeShared<FJsonObject>();
        switch (Stage++)
        {
        case 0:
            McpPlaySession::PauseByCall(World);
            return false;
        case 1:
            Hold->SetStringField(TEXT("subAction"), TEXT("simulate_input"));
            Hold->SetStringField(TEXT("inputAction"), Throttle->GetPathName());
            Hold->SetNumberField(TEXT("value"), 1.0);
            Hold->SetNumberField(TEXT("holdSeconds"), 30.0);
            TestTrue(TEXT("a call holds the action"), McpCaptureResponse(Id, [&]
            {
                GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("control_editor"), Hold, nullptr);
            }, false).bSuccess);
            return false;
        case 2:
        case 3:
            McpPlaySession::StepByCall(World);
            return false;
        case 4:
            TestEqual(TEXT("each stepped frame reads the value held, once"), Input->GetActionValue(Throttle.Get()).Get<float>(), 1.0f);
            World.bDebugPauseExecution = false;
            First = &World;
            UGameplayStatics::OpenLevel(&World, TEXT("/Engine/Maps/Entry"));
            return false;
        case 5:
            Stage -= First.Get() == &World && FPlatformTime::Seconds() < Until; // not there yet
            return false;
        default:
            TestTrue(TEXT("another level is played"), First.Get() != &World);
            TestEqual(TEXT("and the action is not held in it"), Input->GetActionValue(Throttle.Get()).Get<float>(), 0.0f);
            GEditor->RequestEndPlayMap();
            return true;
        }
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Until]() { return !McpHandlerUtils::IsPlaySessionRunning() || FPlatformTime::Seconds() > Until; }));
    return true;
}
#endif
