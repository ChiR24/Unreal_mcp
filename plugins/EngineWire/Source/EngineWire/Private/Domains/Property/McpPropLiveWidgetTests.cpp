// Copyright (c) 2025 EngineWire Contributors
//
// A widget of the running game belongs to its game instance, not to its level. Undo kept one that set_property had changed,
// and as Play ended the engine found the game still referred to and ended the editor.

#include "Core/Requests/McpResponseCaptureRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/TextBlock.h"
#include "Domains/Play/McpPlaySession.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Misc/AutomationTest.h"
#include "ScopedTransaction.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPropLiveWidgetTest, "EngineWire.Property.LiveWidget",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPropLiveWidgetTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    TestFalse(TEXT("a game instance class's defaults are no running game"), McpHandlerUtils::IsOfRunningGame(GetDefault<UGameInstance>()));
    if (!GEditor || McpHandlerUtils::IsPlaySessionRunning())
    {
        AddInfo(TEXT("A Play runs already: nothing to test on."));
        return true;
    }
    McpPlaySession::RequestPlay();
    const double Until = FPlatformTime::Seconds() + 90.0;
    const TSharedRef<int32> Left = MakeShared<int32>(0); // what the history is to hold once Play is over
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Until, Left]() -> bool
    {
        const UWorld* Game = McpHandlerUtils::GetPlayWorld();
        if (!Game || !Game->HasBegunPlay())
        {
            return FPlatformTime::Seconds() > Until;
        }
        // Made as CreateWidget makes one: inside the game instance, with the flag that has undo record it.
        UTextBlock* const Text = NewObject<UTextBlock>(Game->GetGameInstance(), NAME_None, RF_Transactional);
        const int32 Steps = GEditor->Trans->GetQueueLength();
        const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
        Payload->SetStringField(TEXT("action"), TEXT("set_property"));
        Payload->SetStringField(TEXT("objectPath"), Text->GetPathName());
        Payload->SetStringField(TEXT("propertyName"), TEXT("RenderOpacity"));
        Payload->SetNumberField(TEXT("value"), 0.5);
        const FString Id = TEXT("live-widget-test");
        const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&]
        {
            GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("inspect"), Payload, nullptr);
        }, false);
        TestTrue(FString::Printf(TEXT("the widget is changed (%s)"), *Reply.Message), Reply.bSuccess && Text->GetRenderOpacity() == 0.5f);
        TestEqual(TEXT("and undo holds nothing of it"), GEditor->Trans->GetQueueLength(), Steps);
        // One recorded by something else (the details panel records it): the history goes before the engine looks through it.
        Text->SetFlags(RF_Transactional);
        {
            const FScopedTransaction Step(FText::FromString(TEXT("Live widget test")));
            Text->Modify();
            Text->SetRenderOpacity(0.25f);
        }
        // UE 5.9 knows such a widget for the game's and keeps the step out by itself; before, the whole history goes with it.
        const int32 Now = GEditor->Trans->GetQueueLength();
        *Left = Now == Steps ? Steps : 0;
        TestTrue(FString::Printf(TEXT("a step that holds the widget is kept until then or not at all (%d after %d)"), Now, Steps), Now == Steps || Now == Steps + 1);
        GEditor->RequestEndPlayMap();
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Until, Left]() -> bool
    {
        if (McpHandlerUtils::IsPlaySessionRunning() && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestEqual(TEXT("Play is over, the editor is there and the history holds nothing of the game"), GEditor->Trans->GetQueueLength(), *Left);
        return true;
    }));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
