#include "Domains/WidgetAuthoring/McpWidgetActions.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetBPLoading.h"
#include "Domains/WidgetAuthoring/McpWidgetPayload.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Widget.h"
#include "Components/TextBlock.h"
#include "Domains/WidgetAuthoring/Styling/McpWidgetStyleColor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Properties/McpPropApply.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "EngineWireSubsystem.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "UObject/UnrealType.h"
#include "WidgetBlueprint.h"

namespace WidgetAuthoringHandlers
{
bool HandleWidgetAuthoringStyleClipping(
    UEngineWireSubsystem& Subsystem,
    const FString& RequestId,
    const FString& SubAction,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
    TSharedPtr<FJsonObject> ResultJson)
{
    using namespace WidgetAuthoringHelpers;
    if (SubAction.Equals(TEXT("set_style"), ESearchCase::IgnoreCase) ||
        SubAction.Equals(TEXT("set_clipping"), ESearchCase::IgnoreCase))
    {
        FString WidgetPath = GetJsonStringField(Payload, TEXT("widgetPath"));
        FString SlotName = GetSlotName(Payload);

        UWidgetBlueprint* WidgetBP = nullptr;
        UWidget* Widget = ResolveWidgetTarget(Subsystem, RequestId, RequestingSocket, Payload, WidgetBP);
        if (!Widget)
        {
            return true;
        }
        // Every reply names the Widget Blueprint it saved into. Neither widgetPath nor assetPath was
        // there, so the receipt of a style or clipping change carried no handle and no change.
        ResultJson->SetStringField(TEXT("widgetPath"), WidgetBlueprintPackagePath(WidgetBP));

        if (SubAction.Equals(TEXT("set_clipping"), ESearchCase::IgnoreCase))
        {
            FString ClippingStr = GetJsonStringField(Payload, TEXT("clipping"), TEXT("Inherit"));
            // The enum's own names, case ignored; its hidden _MAX entry is no clipping mode.
            const UEnum* ClippingEnum = StaticEnum<EWidgetClipping>();
            const int64 ClippingValue = ClippingEnum->GetValueByNameString(ClippingStr);
            if (ClippingValue == INDEX_NONE || ClippingValue >= ClippingEnum->GetMaxEnumValue())
            {
                // An unknown name used to reset clipping to Inherit and report success.
                Subsystem.SendAutomationError(RequestingSocket, RequestId, FString::Printf(
                    TEXT("clipping '%s' is not one of Inherit, ClipToBounds, ClipToBoundsWithoutIntersecting, ClipToBoundsAlways, OnDemand."),
                    *ClippingStr), TEXT("INVALID_ARGUMENT"));
                return true;
            }
            Widget->SetClipping(static_cast<EWidgetClipping>(ClippingValue));
            WidgetBP->MarkPackageDirty();
            const bool bSaveSucceeded = McpSafeAssetSave(WidgetBP);

            ResultJson->SetStringField(TEXT("mode"), TEXT("write"));
            ResultJson->SetStringField(TEXT("propertyName"), TEXT("Clipping"));
            ResultJson->SetStringField(TEXT("value"), ClippingStr);
            ResultJson->SetStringField(TEXT("widgetName"), SlotName);
            ResultJson->SetStringField(TEXT("widgetClass"), Widget->GetClass()->GetName());
            ResultJson->SetBoolField(TEXT("saved"), bSaveSucceeded);
        }
        else if (SubAction.Equals(TEXT("set_style"), ESearchCase::IgnoreCase))
        {
            // Convenience fields from the published contract (fontSize,
            // colorAndOpacity, text) applied through the widget API; the generic
            // reflection path below still handles propertyName/value.
            if (!Payload->HasField(TEXT("propertyName")))
            {
                TArray<TSharedPtr<FJsonValue>> Applied;
                FString Unsupported;
                // Every field checked before any is written: a later one refused left the earlier writes behind.
                TArray<TSharedPtr<FJsonValue>> Checked;
                if (!McpApplyWidgetStyleConvenience(Widget, Payload, MakeShared<FJsonObject>(), Checked, Unsupported, false) ||
                    !McpApplyWidgetStyleConvenience(Widget, Payload, ResultJson, Applied, Unsupported, true))
                {
                    SendStandardErrorResponse(&Subsystem, RequestingSocket, RequestId,
                        TEXT("STYLE_FIELD_UNSUPPORTED"), Unsupported, ResultJson);
                    return true;
                }
                if (Applied.Num() > 0)
                {
                    Widget->Modify();
                    FBlueprintEditorUtils::MarkBlueprintAsModified(WidgetBP);
                    // Saved like set_clipping and the reflection path below: a
                    // convenience edit (text, colour, rounding, sounds) stayed dirty
                    // in memory, so an editor restart or a package build dropped it.
                    const bool bStyleSaved = McpSafeAssetSave(WidgetBP);
                    ResultJson->SetBoolField(TEXT("saved"), bStyleSaved);
                    ResultJson->SetStringField(TEXT("widgetName"), SlotName);
                    ResultJson->SetStringField(TEXT("widgetClass"), Widget->GetClass()->GetName());
                    // `applied` is the layout object every layout setter declares; the list of style
                    // fields written used to go there, so a successful write came back as an
                    // OUTPUT_SCHEMA_VIOLATION error. The list now has its own field.
                    ResultJson->SetArrayField(TEXT("appliedFields"), Applied);
                    ResultJson->SetObjectField(TEXT("applied"), McpDescribeWidgetLayout(Widget));
                    Subsystem.SendAutomationResponse(RequestingSocket, RequestId, true, TEXT("Style applied"), ResultJson);
                    return true;
                }
            }
            // Generic property setter via UE reflection — works on any widget class, any property
            FString PropertyName = GetJsonStringField(Payload, TEXT("propertyName"));
            const TSharedPtr<FJsonValue> Given = Payload->TryGetField(TEXT("value"));
            FString Value; // as given, for the reply; a struct or a list is read back in exportedValue alone
            McpJsonScalarToString(Given, Value);

            if (PropertyName.IsEmpty())
            {
                Subsystem.SendAutomationError(RequestingSocket, RequestId,
                    TEXT("set_style needs at least one of colorAndOpacity, fontSize, text, justification, texturePath, renderOpacity, ")
                    TEXT("cornerRadius, hoverSoundPath, pressSoundPath, or propertyName (with value to write it, without to read it)."),
                    TEXT("MISSING_PARAMETER"));
                return true;
            }

            // A dotted path reaches into a struct (Font.OutlineSettings.OutlineSize) through the resolver the
            // object and component property writers share; a flat lookup refused every struct member.
            void* Container = Widget;
            FString ResolvedPath;
            FString ResolveError;
            FProperty* Prop = McpResolvePropertyPath(Widget, PropertyName, Container, ResolvedPath, ResolveError);
            if (!Prop && PropertyName.Equals(TEXT("Style"), ESearchCase::IgnoreCase))
            {
                Prop = FindWidgetStyleProperty(Widget->GetClass());
                Container = Widget;
                ResolvedPath = Prop ? Prop->GetName() : PropertyName;
            }
            if (!Prop)
            {
                Subsystem.SendAutomationError(RequestingSocket, RequestId,
                    FString::Printf(TEXT("Property '%s' not found on widget '%s' (class %s): %s"), *PropertyName, *SlotName, *Widget->GetClass()->GetName(), *ResolveError),
                    TEXT("PROPERTY_NOT_FOUND"));
                return true;
            }
            PropertyName = ResolvedPath;

            void* ValuePtr = Prop->ContainerPtrToValuePtr<void>(Container);

            if (!Given.IsValid())
            {
                // READ mode — value field not present, export and return current value
                FString ExportedValue;
                MCP_PROPERTY_EXPORT_TEXT(Prop, ExportedValue, ValuePtr, ValuePtr, Widget, PPF_None);

                ResultJson->SetStringField(TEXT("mode"), TEXT("read"));
                McpHandlerUtils::MarkNoAssetsChanged(ResultJson); // a read: the widgetPath above is identity, not a change
                ResultJson->SetStringField(TEXT("propertyName"), PropertyName);
                ResultJson->SetStringField(TEXT("value"), ExportedValue);
                ResultJson->SetStringField(TEXT("widgetName"), SlotName);
                ResultJson->SetStringField(TEXT("widgetClass"), Widget->GetClass()->GetName());
            }
            else
            {
                // WRITE mode — set the property value
                Widget->Modify();

                FString Why;
                if (!ApplyJsonValueToProperty(Container, Prop, Given, Why))
                {
                    Subsystem.SendAutomationError(RequestingSocket, RequestId,
                        FString::Printf(TEXT("Failed to set '%s' on widget '%s': %s"), *PropertyName, *SlotName, *Why),
                        TEXT("SET_PROPERTY_FAILED"));
                    return true;
                }

                FPropertyChangedEvent ChangeEvent(Prop);
                Widget->PostEditChangeProperty(ChangeEvent);

                // Export the value back to verify what was actually set
                FString ExportedValue;
                MCP_PROPERTY_EXPORT_TEXT(Prop, ExportedValue, ValuePtr, ValuePtr, Widget, PPF_None);

                ResultJson->SetStringField(TEXT("mode"), TEXT("write"));
                ResultJson->SetStringField(TEXT("propertyName"), PropertyName);
                ResultJson->SetStringField(TEXT("value"), Value);
                ResultJson->SetStringField(TEXT("exportedValue"), ExportedValue);
                ResultJson->SetStringField(TEXT("widgetName"), SlotName);
                ResultJson->SetStringField(TEXT("widgetClass"), Widget->GetClass()->GetName());

                // Property change — mark dirty and save, do NOT recompile (that wipes instance values)
                WidgetBP->MarkPackageDirty();
                ResultJson->SetBoolField(TEXT("saved"), McpSafeAssetSave(WidgetBP));
            }
        }

        FString ModeStr;
        bool bIsRead = ResultJson->TryGetStringField(TEXT("mode"), ModeStr) && ModeStr == TEXT("read");
        FString Msg = bIsRead
            ? FString::Printf(TEXT("%s property read"), *SubAction)
            : FString::Printf(TEXT("%s applied"), *SubAction);
        ResultJson->SetStringField(TEXT("message"), Msg);

        Subsystem.SendAutomationResponse(RequestingSocket, RequestId, true, Msg, ResultJson);
        return true;
    }

    return false;
}
}
