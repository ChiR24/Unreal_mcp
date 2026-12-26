// McpWidgetPreservationTests.cpp — a widget edit that fails says so and moves nothing: a save the disk did not take, and a
// widget sent into a panel that is full.

#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetBPLoading.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetTreeMutation.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Testing/McpIsolatedTest.h"
#include "WidgetBlueprint.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveWidgetSave, "EngineWire.Preservation.WidgetSave", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveWidgetSave::RunTest(const FString&)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    UPackage* Package = McpCreatePackageOrNull(TEXT("/Temp/McpWidgetSave_") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
    if (!TestNotNull(TEXT("private package"), Package)) return false;
    UWidgetBlueprint* BP = Cast<UWidgetBlueprint>(FKismetEditorUtilities::CreateBlueprint(UUserWidget::StaticClass(), Package,
        TEXT("WBP_Unsaved"), BPTYPE_Normal, UWidgetBlueprint::StaticClass(), UWidgetBlueprintGeneratedClass::StaticClass()));
    ON_SCOPE_EXIT { McpLetGoBlueprint(BP); Package->SetDirtyFlag(false); Package->MarkAsGarbage(); };
    if (!TestNotNull(TEXT("widget blueprint"), BP)) return false;
    auto* Bridge = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
    const FString Id = FGuid::NewGuid().ToString();
    const auto Result = MakeShared<FJsonObject>();
    const auto Reply = McpCaptureResponse(Id, [&] {
        TestFalse(TEXT("no second success reply"), WidgetAuthoringHelpers::SaveWidgetOrReply(*Bridge, Id, nullptr, BP, Result));
    }, false);
    TestTrue(TEXT("compiled, not saved"), Result->GetBoolField(TEXT("compiled")) && !Result->GetBoolField(TEXT("saved")));
    TestEqual(TEXT("save refused by the real sink"), Reply.ErrorCode, FString(TEXT("SAVE_FAILED")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveOccupiedPanel, "EngineWire.Preservation.OccupiedPanel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveOccupiedPanel::RunTest(const FString&)
{
    UWidgetBlueprint* BP = NewObject<UWidgetBlueprint>();
    if (!BP->WidgetTree) BP->WidgetTree = NewObject<UWidgetTree>(BP);
    UWidgetTree* Tree = BP->WidgetTree;
    UCanvasPanel* Root = Tree->ConstructWidget<UCanvasPanel>();
    Tree->RootWidget = Root;
    UBorder* Full = Tree->ConstructWidget<UBorder>();
    UBorder* Child = Tree->ConstructWidget<UBorder>();
    UBorder* Kept = Tree->ConstructWidget<UBorder>();
    Root->AddChild(Full);
    Full->AddChild(Kept);
    UCanvasPanelSlot* Slot = Root->AddChildToCanvas(Child);
    if (!TestNotNull(TEXT("original slot"), Slot)) return false;
    Slot->SetPosition(FVector2D(7, 19));
    TestFalse(TEXT("full border refused"), WidgetAuthoringHelpers::SafeAddWidgetToTree(BP, Child, Full->GetName()));
    TestTrue(TEXT("child, index and slot intact"), Child->GetParent() == Root && Root->GetChildIndex(Child) == 1 && Child->Slot == Slot);
    TestTrue(TEXT("layout and destination intact"), Slot->GetPosition() == FVector2D(7, 19) && Full->GetChildAt(0) == Kept);
    return true;
}
#endif
