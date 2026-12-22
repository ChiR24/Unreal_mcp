#include "Domains/WidgetAuthoring/McpWidgetActions.h"
#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/McpCapabilityAuthorization.h"

#include "Animation/WidgetAnimation.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Widget.h"
#include "Dom/JsonObject.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetBPLoading.h"
#include "Foundation/Blueprint/McpBlueprintUndoStep.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "WidgetBlueprint.h"

bool UEngineWireSubsystem::HandleManageWidgetAuthoringAction(
    const FString& RequestId,
    const FString& Action,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    // The handler table routes manage_widget_authoring here with the sub-action in its payload.
    const FString SubAction = GetJsonStringField(Payload, TEXT("subAction"));

    // Accept `name` + `path`/`folder` wherever a handler expects `widgetPath`.
    if (!Payload->HasField(TEXT("widgetPath")))
    {
        FString TemplateName;
        if (Payload->TryGetStringField(TEXT("name"), TemplateName) &&
            !TemplateName.IsEmpty())
        {
            FString TemplateFolder;
            if (!Payload->TryGetStringField(TEXT("folder"), TemplateFolder) ||
                TemplateFolder.IsEmpty())
            {
                Payload->TryGetStringField(TEXT("path"), TemplateFolder);
            }
            if (!TemplateFolder.IsEmpty())
            {
                const FString Given = TemplateFolder;
                TemplateFolder = McpRootedContentPath(Given);
                if (TemplateFolder.IsEmpty())
                {
                    SendAutomationError(RequestingSocket, RequestId, McpPathRefusalMessage(TEXT("path"), Given), McpAuthorizationCodes::PathNotPermitted);
                    return true;
                }
            }
            if (!TemplateFolder.IsEmpty())
            {
                Payload->SetStringField(TEXT("widgetPath"),
                                        TemplateFolder / TemplateName);
            }
        }
    }

    // One undo step for an edit of an existing Widget Blueprint, as the designer records one: the Blueprint, its
    // widget tree and every widget in it (a widget records its slot with itself) are recorded before a handler changes
    // anything, so what it adds, moves, restyles, renames or removes comes back with undo. So is every animation with
    // its scene, tracks and sections: an animation edit changes them, and a widget's rename changes the bindings of
    // the animations that drive it. For a binding the Blueprint's graphs and their nodes are recorded as well, where
    // its event and its call are wired. Nothing is marked dirty by that. The step is handed over
    // (FMcpOwnTransaction::Hand): it ends before each compile and save the handler runs and the next begins after it,
    // so nothing is compiled inside a step and what the handler changes afterwards is recorded too; the buffer keeps
    // none for a step that changed nothing. Of the edits of a tree only arrange_widgets left a step before: after any
    // other, undo took back the call before it, and a failed script's rollback left the widget edit in place.
    // Not for the reads, a Blueprint still to be made, a new parent class (the class is rebuilt on another), or the
    // sub-actions that record steps of their own: a viewmodel's bindings, a field's notify flag and arrange_widgets.
    const bool bAnimations = SubAction.Contains(TEXT("animation"));
    const bool bTreeEdit = !SubAction.StartsWith(TEXT("get_")) && !SubAction.StartsWith(TEXT("audit_")) &&
        !SubAction.StartsWith(TEXT("preview_")) && !SubAction.StartsWith(TEXT("list_")) &&
        (!SubAction.StartsWith(TEXT("create_")) || bAnimations) && !SubAction.StartsWith(TEXT("compile_")) &&
        !SubAction.Contains(TEXT("viewmodel")) &&
        SubAction != TEXT("set_field_notify") && SubAction != TEXT("set_widget_parent_class") &&
        SubAction != TEXT("arrange_widgets");
    const TWeakObjectPtr<UWidgetBlueprint> Subject(bTreeEdit
        ? WidgetAuthoringHelpers::LoadWidgetBlueprint(GetJsonStringField(Payload, TEXT("widgetPath"))) : nullptr);
    const bool bGraphs = SubAction.StartsWith(TEXT("bind_"));
    const TFunction<void()> Record = [Subject, bGraphs]()
    {
        UWidgetBlueprint* Blueprint = Subject.Get();
        if (!Blueprint || !Blueprint->WidgetTree)
        {
            return;
        }
        const auto RecordObject = [](UObject* Object)
        {
            Object->SetFlags(RF_Transactional);
            Object->Modify(false);
        };
        Blueprint->Modify(false);
        RecordObject(Blueprint->WidgetTree);
        Blueprint->WidgetTree->ForEachWidget([&RecordObject](UWidget* Widget) { RecordObject(Widget); });
        // An animation's bindings, and inside it the scene with its tracks, sections and keys.
        for (int32 Index = 0; Index < Blueprint->Animations.Num(); ++Index)
        {
            FMcpOwnTransaction::RecordAsset(Blueprint->Animations[Index]);
        }
        if (bGraphs)
        {
            McpRecordBlueprintEdit(Blueprint);
        }
    };
    const FMcpOwnTransaction::FHandOver Step(FText::FromString(TEXT("Widget: ") + SubAction),
                                             Subject.IsValid() ? Record : TFunction<void()>());

    TSharedPtr<FJsonObject> ResultJson = McpHandlerUtils::CreateResultObject();
    using namespace WidgetAuthoringHandlers;
    static constexpr FWidgetAuthoringActionHandler Handlers[] = {
        HandleWidgetAuthoringCreation,
        HandleWidgetAuthoringTypedComponents,
        HandleWidgetAuthoringTypedPanels,
        HandleWidgetAuthoringInfo,
        HandleWidgetAuthoringCanvasSlotGeometry,
        HandleWidgetAuthoringSlotAppearance,
        HandleWidgetAuthoringStyleClipping,
        HandleWidgetAuthoringEventBindings,
        HandleWidgetAuthoringAnimationCore,
        HandleWidgetAuthoringPreview,
        HandleWidgetAuthoringAudit,
        HandleWidgetAuthoringArrange,
        HandleWidgetAuthoringGenericComponent,
        HandleWidgetAuthoringManipulation,
        HandleWidgetAuthoringDuplicate,
        HandleWidgetAuthoringAdvancedStyling,
        HandleWidgetAuthoringAnimationQueries,
        HandleWidgetAuthoringLocalization,
        HandleWidgetAuthoringHudElements,
        HandleWidgetAuthoringTreeBuild,
        HandleWidgetAuthoringScreens,
        HandleWidgetAuthoringPropertyBindings,
        HandleWidgetAuthoringViewModels,
        HandleWidgetAuthoringTheme,
        HandleWidgetAuthoringDiegetic
    };

    for (FWidgetAuthoringActionHandler Handler : Handlers)
    {
        if (Handler(*this, RequestId, SubAction, Payload, RequestingSocket, ResultJson))
        {
            return true;
        }
    }

    return false;
}
