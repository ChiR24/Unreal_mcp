#include "Domains/WidgetAuthoring/McpWidgetActions.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetBPLoading.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetTreeMutation.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetValidate.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Components/PanelWidget.h"

#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "EngineWireSubsystem.h"
#include "WidgetBlueprint.h"

namespace WidgetAuthoringHandlers
{
bool AddConfiguredWidget(
    UEngineWireSubsystem& Subsystem,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
    TSharedPtr<FJsonObject> ResultJson,
    UClass* WidgetClass,
    const TCHAR* DefaultSlotName,
    const TCHAR* Label,
    TFunctionRef<void(UWidget*)> Configure,
    const TFunction<void()>& BeforeConstruct)
{
    using namespace WidgetAuthoringHelpers;
    const FString WidgetPath = GetJsonStringField(Payload, TEXT("widgetPath"));
    if (WidgetPath.IsEmpty())
    {
        Subsystem.SendAutomationError(RequestingSocket, RequestId, TEXT("Missing required parameter: widgetPath"), TEXT("MISSING_PARAMETER"));
        return true;
    }

    FString SlotName = GetJsonStringField(Payload, TEXT("slotName"), DefaultSlotName);
    UWidgetBlueprint* WidgetBP = LoadWidgetBlueprintOrReply(Subsystem, RequestId, RequestingSocket, WidgetPath);
    if (!WidgetBP)
    {
        return true;
    }

    // Unnamed, a second add is a second widget (it used to re-configure the first one); named, a
    // taken name is refused before anything is built.
    if (!Payload->HasField(TEXT("slotName")) && WidgetBP->WidgetTree->FindWidget(FName(*SlotName)))
    {
        SlotName = McpFreeWidgetName(WidgetBP, FName(*SlotName));
    }
    const FString NameConflict = McpWidgetNameConflict(WidgetBP, FName(*SlotName));
    if (!NameConflict.IsEmpty())
    {
        Subsystem.SendAutomationError(RequestingSocket, RequestId, FString::Printf(
            TEXT("Nothing was added: %s. Pick another slotName, e.g. '%s'."), *NameConflict, *McpFreeWidgetName(WidgetBP, FName(*SlotName))),
            TEXT("NAME_CONFLICT"));
        return true;
    }

    // What the add needs compiled or saved first (a list view's entry Blueprint) happens before the widget is made. The
    // undo step records a widget as it is made, and a compile ends the step so far: a step that only made an object is
    // one the editor discards, and undoing the add then left the widget alive under the tree, where the next compile
    // renamed it away and a redo brought back that renamed copy.
    if (BeforeConstruct)
    {
        BeforeConstruct();
    }
    McpReleaseWidgetName(WidgetBP->WidgetTree, FName(*SlotName));
    UWidget* Widget = WidgetBP->WidgetTree->ConstructWidget<UWidget>(WidgetClass, FName(*SlotName));

    // Registering the GUID first keeps compilation from tripping the
    // "Variable was deleted but still has a GUID" ensure.
    RegisterWidgetGuid(WidgetBP, Widget);
    Configure(Widget);

    // SafeAddWidgetToTree handles root replacement and applies canvas geometry;
    // a failed insert rolls the widget back out.
    if (!SafeAddWidgetToTree(WidgetBP, Widget, ResolveParentSlotName(Payload), Payload))
    {
        McpDiscardNewWidget(WidgetBP, Widget);
        Subsystem.SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("Failed to add %s to widget tree"), Label), TEXT("TREE_ERROR"));
        return true;
    }

    // index places it among its parent's children (0 first), as reparent_widget's does; left out, it goes last. A
    // widget meant for the top of a box took an add and a reparent.
    UPanelWidget* Parent = Widget->GetParent();
    if (Parent && Payload->HasField(TEXT("index")))
    {
        Parent->ShiftChild(FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("index"), 0)), 0, Parent->GetChildrenCount() - 1), Widget);
    }
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WidgetBP);

    FString ValidationError;
    if (!ValidateWidgetCreation(WidgetBP, SlotName, ValidationError))
    {
        // The widget comes back out, so a failed compile does not leave the Blueprint broken.
        McpDiscardNewWidget(WidgetBP, Widget);
        MarkWidgetBlueprintModifiedAndSave(WidgetBP);
        ValidationError += TEXT(" The widget was removed again.");
        Subsystem.SendAutomationError(RequestingSocket, RequestId, ValidationError, TEXT("ENGINE_ERROR"));
        return true;
    }
    // Every widget added here is a variable, so the generated class gets its property now: an edit_graph
    // step naming it right after this call failed as "not marked as a variable" until a compile.
    CompileAndSaveWidgetBlueprint(WidgetBP, ResultJson);

    const FString Message = FString::Printf(TEXT("Added %s"), Label);
    ResultJson->SetStringField(TEXT("message"), Message);
    ResultJson->SetStringField(TEXT("widgetPath"), WidgetAuthoringHelpers::WidgetBlueprintPackagePath(WidgetBP));
    ResultJson->SetStringField(TEXT("slotName"), SlotName);
    if (Parent)
    {
        ResultJson->SetNumberField(TEXT("index"), Parent->GetChildIndex(Widget));
    }
    McpHandlerUtils::AddVerification(ResultJson, WidgetBP);
    Subsystem.SendAutomationResponse(RequestingSocket, RequestId, true, Message, ResultJson);
    return true;
}
}
