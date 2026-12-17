#include "Domains/WidgetAuthoring/Components/McpWidgetListEntry.h"
#include "Components/ListViewBase.h"
#include "Domains/WidgetAuthoring/McpWidgetActions.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetBPLoading.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetGuidRegistry.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetTreeMutation.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetValidate.h"

#include "Blueprint/WidgetTree.h"
#include "Components/PanelWidget.h"
#include "Components/TextBlock.h"
#include "Components/Widget.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"
#include "WidgetBlueprint.h"

namespace WidgetAuthoringHandlers
{
bool HandleWidgetAuthoringGenericComponent(
    UEngineWireSubsystem& Subsystem,
    const FString& RequestId,
    const FString& SubAction,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
    TSharedPtr<FJsonObject> ResultJson)
{
    using namespace WidgetAuthoringHelpers;
    // add_widget_component - Generic action to add any UWidget-derived component
    if (SubAction.Equals(TEXT("add_widget_component"), ESearchCase::IgnoreCase))
    {
        FString WidgetPath = GetJsonStringField(Payload, TEXT("widgetPath"));
        if (WidgetPath.IsEmpty())
        {
            Subsystem.SendAutomationError(RequestingSocket, RequestId, TEXT("Missing required parameter: widgetPath"), TEXT("MISSING_PARAMETER"));
            return true;
        }

        FString ComponentType = GetJsonStringField(Payload, TEXT("componentType"));
        if (ComponentType.IsEmpty())
        {
            Subsystem.SendAutomationError(RequestingSocket, RequestId, TEXT("Missing required parameter: componentType"), TEXT("MISSING_PARAMETER"));
            return true;
        }

        // slotName and parentSlot, the names every other add_content_widget kind takes.
        FString ComponentName = GetJsonStringField(Payload, TEXT("slotName"));
        if (ComponentName.IsEmpty())
        {
            ComponentName = ComponentType + TEXT("_") + FGuid::NewGuid().ToString().Left(8);
        }

        UWidgetBlueprint* WidgetBP = LoadWidgetBlueprintOrReply(Subsystem, RequestId, RequestingSocket, WidgetPath);
        if (!WidgetBP)
        {
            return true;
        }

        // parentSlot must name a panel; without it the root takes the widget (SafeAddWidgetToTree
        // makes a canvas root when there is none). A name that missed used to seat it at the root.
        FString ParentSlot;
        const FString ParentName = ResolveParentSlotName(Payload);
        if (!ParentName.IsEmpty())
        {
            const UPanelWidget* Parent = Cast<UPanelWidget>(WidgetBP->WidgetTree->FindWidget(FName(*ParentName)));
            if (!Parent)
            {
                Subsystem.SendAutomationError(RequestingSocket, RequestId, FString::Printf(
                    TEXT("parentSlot '%s' is not a panel in '%s' (get_widget_info lists the tree)."), *ParentName, *WidgetPath),
                    TEXT("PARENT_NOT_FOUND"));
                return true;
            }
            ParentSlot = Parent->GetName();
        }

        // "Text" and "ComboBox" are shorthands; every other name resolves as a class:
        // a bare UMG/engine name ("TextBlock", "BackgroundBlur", any case), a /Script
        // path, or a Widget Blueprint path. Reflected names carry no "U" prefix.
        FString TypeName = ComponentType;
        if (TypeName.Equals(TEXT("Text"), ESearchCase::IgnoreCase)) TypeName = TEXT("TextBlock");
        else if (TypeName.Equals(TEXT("ComboBox"), ESearchCase::IgnoreCase)) TypeName = TEXT("ComboBoxString");
        UClass* WidgetClass = ResolveClassByName(TypeName);
        if (!WidgetClass && TypeName.StartsWith(TEXT("U")))
        {
            WidgetClass = ResolveClassByName(TypeName.Mid(1));
        }

        // An abstract class (Widget, PanelWidget, UserWidget) fired the editor's ensure in NewObject before it came
        // back null; the Designer's palette lists none.
        const bool bAbstract = WidgetClass && WidgetClass->HasAnyClassFlags(CLASS_Abstract);
        if (!WidgetClass || !WidgetClass->IsChildOf(UWidget::StaticClass()) || bAbstract)
        {
            Subsystem.SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("Unknown widget type: %s%s"), *ComponentType,
                    bAbstract ? TEXT(" (an abstract class: no widget is made of it)") : TEXT("")),
                TEXT("UNKNOWN_TYPE"));
            return true;
        }

        const FString NameConflict = McpWidgetNameConflict(WidgetBP, FName(*ComponentName));
        if (!NameConflict.IsEmpty())
        {
            Subsystem.SendAutomationError(RequestingSocket, RequestId, FString::Printf(
                TEXT("Nothing was added: %s. Pick another slotName, e.g. '%s'."), *NameConflict, *McpFreeWidgetName(WidgetBP, FName(*ComponentName))),
                TEXT("NAME_CONFLICT"));
            return true;
        }
        // A List, Tile or Tree View by class name needs its entry class as add_list_view does: without one the Widget
        // Blueprint no longer compiles.
        UClass* EntryClass = nullptr;
        if (WidgetClass->IsChildOf(UListViewBase::StaticClass()))
        {
            FString Code;
            const FString Problem = McpResolveListEntryClass(GetJsonStringField(Payload, TEXT("entryWidgetClass")), EntryClass, Code);
            if (!Problem.IsEmpty())
            {
                Subsystem.SendAutomationError(RequestingSocket, RequestId, Problem, Code);
                return true;
            }
        }
        // The entry Blueprint is given its interface, compiled and saved before the list is made: see AddConfiguredWidget.
        if (EntryClass)
        {
            McpPrepareListEntryClass(EntryClass, ResultJson);
        }
        McpReleaseWidgetName(WidgetBP->WidgetTree, FName(*ComponentName));
        UWidget* NewWidget = WidgetBP->WidgetTree->ConstructWidget<UWidget>(WidgetClass, *ComponentName);
        if (EntryClass)
        {
            McpSetListEntryClass(NewWidget, EntryClass);
        }
        if (!SafeAddWidgetToTree(WidgetBP, NewWidget, ParentSlot, Payload))
        {
            McpDiscardNewWidget(WidgetBP, NewWidget);
            Subsystem.SendAutomationError(RequestingSocket, RequestId, TEXT("Failed to add widget component to widget tree"), TEXT("TREE_ERROR"));
            return true;
        }
        if (UTextBlock* TextWidget = Cast<UTextBlock>(NewWidget))
        {
            FString InitialText = GetJsonStringField(Payload, TEXT("text"));
            if (!InitialText.IsEmpty())
            {
                TextWidget->SetText(FText::FromString(InitialText));
            }
        }

        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WidgetBP);
        CompileAndSaveWidgetBlueprint(WidgetBP, ResultJson); // the new widget is a variable: the class gets its property

        ResultJson->SetStringField(TEXT("widgetPath"), WidgetAuthoringHelpers::WidgetBlueprintPackagePath(WidgetBP));
        ResultJson->SetStringField(TEXT("componentName"), ComponentName);
        ResultJson->SetStringField(TEXT("componentType"), WidgetClass->GetName());
        ResultJson->SetStringField(TEXT("parentName"), NewWidget->GetParent() ? NewWidget->GetParent()->GetName() : FString());

        Subsystem.SendAutomationResponse(RequestingSocket, RequestId, true, TEXT("Widget component added"), ResultJson);
        return true;
    }

    return false;
}
}
