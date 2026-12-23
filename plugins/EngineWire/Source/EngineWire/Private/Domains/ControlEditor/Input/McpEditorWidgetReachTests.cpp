// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlEditor/Input/McpEditorWidgetReach.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/VerticalBox.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"
#include "WidgetBlueprint.h"
#include "Widgets/SWidget.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWidgetReachTest, "EngineWire.ControlEditor.WidgetReach",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A list whose panel holds a row made of its own Blueprint, with a button at the row's top: what the panel disables or
// hides reads as enabled and visible itself, and no player can press it. A popup the list made stands on its own.
bool FMcpWidgetReachTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  UPackage *Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpWidgetReach_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
  UBlueprint *Blueprint = FKismetEditorUtilities::CreateBlueprint(UUserWidget::StaticClass(), Package, TEXT("WBP_Reach"), BPTYPE_Normal,
                                                                  UWidgetBlueprint::StaticClass(), UWidgetBlueprintGeneratedClass::StaticClass());
  McpSafeCompileBlueprint(Blueprint);
  const TSubclassOf<UUserWidget> Class(Blueprint->GeneratedClass);
  UUserWidget *List = World && Class ? CreateWidget<UUserWidget>(World, Class) : nullptr;
  UUserWidget *Row = List ? CreateWidget<UUserWidget>(World, Class) : nullptr;
  UUserWidget *Popup = List ? CreateWidget<UUserWidget>(List, Class) : nullptr;
  const bool bMade = TestTrue(TEXT("a list, its row and its popup"),
                              List && Row && Popup && List->WidgetTree && Row->WidgetTree && Popup->WidgetTree);
  if (bMade) {
    UVerticalBox *Panel = List->WidgetTree->ConstructWidget<UVerticalBox>();
    UButton *Button = Row->WidgetTree->ConstructWidget<UButton>();
    UButton *Apart = Popup->WidgetTree->ConstructWidget<UButton>();
    List->WidgetTree->RootWidget = Panel;
    Row->WidgetTree->RootWidget = Button;
    Popup->WidgetTree->RootWidget = Apart;
    Panel->AddChildToVerticalBox(Row);
    const TSharedRef<SWidget> ListOnScreen = List->TakeWidget();
    const TSharedRef<SWidget> PopupOnScreen = Popup->TakeWidget();
    TestTrue(TEXT("a button in a row of a list can be pressed"), ShownForMcp(Button) && EnabledForMcp(Button));

    Panel->SetIsEnabled(false);
    TestTrue(TEXT("in a disabled panel the button itself still reads enabled"), Button->GetIsEnabled());
    TestFalse(TEXT("but no player can press it"), EnabledForMcp(Button));
    Panel->SetIsEnabled(true);
    TestTrue(TEXT("enabled again, it can be pressed"), EnabledForMcp(Button));

    Panel->SetVisibility(ESlateVisibility::Collapsed);
    TestTrue(TEXT("in a collapsed panel the button itself still reads visible"), Button->IsVisible());
    TestFalse(TEXT("but no player sees it"), ShownForMcp(Button));
    List->SetVisibility(ESlateVisibility::Collapsed);
    TestTrue(TEXT("a popup the hidden list made is seen all the same"), ShownForMcp(Apart) && EnabledForMcp(Apart));
    List->WidgetTree->RootWidget = Popup;
    TestFalse(TEXT("as the top of the list's own tree it is hidden with it"), ShownForMcp(Apart));
    List->WidgetTree->RootWidget = Panel;
    List->ReleaseSlateResources(true);
    Popup->ReleaseSlateResources(true);
  }
  McpLetGoBlueprint(Blueprint);
  Package->MarkAsGarbage();
  return bMade;
}
#endif
