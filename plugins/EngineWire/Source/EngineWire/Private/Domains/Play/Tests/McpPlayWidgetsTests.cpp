// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Play/McpPlaySession.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Blueprint/UserWidget.h"
#include "BlueprintActionDatabase.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "WidgetBlueprint.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlayWidgetsTest, "EngineWire.Play.MinimizedWidgets",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
bool PlayWidgetsCleared(const UUserWidget* Title)
{
    const FBoolProperty* Cleared = Title ? FindFProperty<FBoolProperty>(Title->GetClass(), TEXT("Cleared")) : nullptr;
    return Cleared && Cleared->GetPropertyValue_InContainer(Title);
}
} // namespace

// A title card that clears itself after a Delay, over a game it paused, in a window of the test's own that is never shown:
// Slate leaves it out by the rule it leaves a minimized one out by, and paints none at all with -NullRHI. Slate ticks a widget
// as it paints it: with our tick off the card stands, with it on it clears itself.
bool FMcpPlayWidgetsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (FSlateApplication::Get().IsRenderingOffScreen())
    {
        AddInfo(TEXT("off screen every window is painted, so there is nothing to make up for"));
        return true;
    }
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        AddError(TEXT("this test needs a Play of its own"));
        return false;
    }
    const FString Path = TEXT("/Temp/McpPlayWidgets_") + FGuid::NewGuid().ToString(EGuidFormats::Digits) / TEXT("WBP_Title");
    UBlueprint* Title = FKismetEditorUtilities::CreateBlueprint(UUserWidget::StaticClass(), CreatePackage(*Path), TEXT("WBP_Title"), BPTYPE_Normal,
                                                                UWidgetBlueprint::StaticClass(), UWidgetBlueprintGeneratedClass::StaticClass());
    FEdGraphPinType Bool;
    Bool.PinCategory = TEXT("bool");
    FBlueprintEditorUtils::AddMemberVariable(Title, TEXT("Cleared"), Bool);
    McpSafeCompileBlueprint(Title);
    FBlueprintActionDatabase::Get().RefreshAssetActions(Title); // an asset the registry never heard of is not listed by itself
    const TSharedPtr<FJsonObject> Code = MakeShared<FJsonObject>();
    Code->SetStringField(TEXT("action"), TEXT("write_graph_from_code"));
    Code->SetStringField(TEXT("blueprintPath"), Path);
    Code->SetStringField(TEXT("code"), TEXT("(event UserInterface|EventConstruct (Utilities|FlowControl|Delay 0.2) (Variables|Default|SetCleared true))"));
    const FString Id = TEXT("play-widgets-test");
    const FMcpCapturedResponse Written = McpCaptureResponse(Id, [&]
    {
        GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_blueprint"), Code, nullptr);
    }, false);
    if (!TestTrue(FString::Printf(TEXT("the title is written (%s)"), *Written.Message), Written.bSuccess))
    {
        return false;
    }
    const TSharedRef<SWindow> Unseen = SNew(SWindow).ClientSize(FVector2D(200.0, 100.0));
    FSlateApplication::Get().AddWindow(Unseen, false);
    McpPlaySession::RequestPlay();
    const TStrongObjectPtr<UClass> Class(Title->GeneratedClass.Get());
    const double Until = FPlatformTime::Seconds() + 60.0;
    // Stage 0 waits for the game, 1 for a card that should stand (two seconds), 2 for the same card to clear.
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Class, Unseen, Until, Stage = 0, Next = 0.0, Card = TWeakObjectPtr<UUserWidget>()]() mutable -> bool
    {
        UWorld* World = McpHandlerUtils::GetPlayWorld();
        APlayerController* Player = World && World->HasBegunPlay() ? World->GetFirstPlayerController() : nullptr;
        const double Now = FPlatformTime::Seconds();
        if (Stage == 0 && !Player && Now < Until)
        {
            return false;
        }
        if (Stage == 0 && Player)
        {
            McpPlaySession::WatchWidgets(false);
            Card = CreateWidget<UUserWidget>(Player, Class.Get());
            Unseen->SetContent(Card->TakeWidget());
            UGameplayStatics::SetGamePaused(World, true);
            Next = Now + 2.0;
            Stage = 1;
            return false;
        }
        if (Stage == 1 && Player && Now < Next)
        {
            return false;
        }
        if (Stage == 1 && Player)
        {
            TestFalse(TEXT("Slate alone leaves the card standing"), PlayWidgetsCleared(Card.Get()));
            McpPlaySession::WatchWidgets(true);
            Next = Now + 10.0;
            Stage = 2;
            return false;
        }
        if (Stage == 2 && Player && Now < Next && !PlayWidgetsCleared(Card.Get()))
        {
            return false;
        }
        TestTrue(TEXT("ticked though its window is not painted, it clears itself"), PlayWidgetsCleared(Card.Get()));
        McpPlaySession::WatchWidgets(true);
        Unseen->SetContent(SNullWidget::NullWidget);
        Unseen->RequestDestroyWindow();
        GEditor->RequestEndPlayMap();
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Until]() { return !McpHandlerUtils::IsPlaySessionRunning() || FPlatformTime::Seconds() > Until + 30.0; }));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
