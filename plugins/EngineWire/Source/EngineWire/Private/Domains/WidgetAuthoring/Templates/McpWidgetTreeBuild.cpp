#include "Domains/WidgetAuthoring/McpWidgetActions.h"
#include "Domains/WidgetAuthoring/McpWidgetPayload.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetBPLoading.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetValidate.h"
#include "Domains/WidgetAuthoring/Templates/McpWidgetSpec.h"
#include "Kismet2/BlueprintEditorUtils.h"

#include "Blueprint/WidgetTree.h"
#include "Components/PanelWidget.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetTreeMutation.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "EngineWireSubsystem.h"
#include "WidgetBlueprint.h"

// add_widget_tree: a whole layout (panels, borders, text, images and their slots) built from one
// nested description. A HUD used to cost an add_* call per widget plus a set_style call per look.
namespace WidgetAuthoringHelpers
{
namespace
{
constexpr int32 MaxWidgetTreeNodes = 200;

const TArray<FString>& WidgetTreeNodeKeys()
{
    static const TArray<FString> Keys = {
        TEXT("type"), TEXT("name"), TEXT("children"), TEXT("slot"), TEXT("text"), TEXT("fontSize"), TEXT("color"),
        TEXT("justify"), TEXT("autoWrap"), TEXT("percent"), TEXT("visibility"), TEXT("opacity"), TEXT("padding"),
        TEXT("radius"), TEXT("imageSize"), TEXT("value"), TEXT("checked"), TEXT("width"), TEXT("height"),
        TEXT("maxHeight"), TEXT("options"), TEXT("selected"), TEXT("foreground"), TEXT("slotPadding"),
        TEXT("minSlotSize"), TEXT("texture"), TEXT("typeface"), TEXT("fontFamily"), TEXT("letterSpacing"),
        TEXT("copyStyleFrom"), TEXT("outline"), TEXT("outlineColor"), TEXT("outlineWidth"), TEXT("shadowOffset"),
        TEXT("shadowColor"), TEXT("material")};
    return Keys;
}

const TArray<FString>& WidgetTreeSlotKeys()
{
    static const TArray<FString> Keys = {
        TEXT("anchors"), TEXT("alignment"), TEXT("position"), TEXT("size"), TEXT("offsets"), TEXT("autoSize"),
        TEXT("z"), TEXT("padding"), TEXT("hAlign"), TEXT("vAlign"), TEXT("fill"), TEXT("row"), TEXT("column")};
    return Keys;
}

FString WidgetTreeUnknownKey(const TSharedPtr<FJsonObject>& Object, const TArray<FString>& Known)
{
    for (const auto& Pair : Object->Values)
    {
        const FString PairKey(*Pair.Key);
        if (!Known.Contains(PairKey))
        {
            return PairKey;
        }
    }
    return FString();
}
}

FString McpValidateWidgetTreeSpec(const TSharedPtr<FJsonObject>& Node, const FString& Where, int32& InOutCount)
{
    if (!Node.IsValid())
    {
        return FString::Printf(TEXT("%s is not an object {type, name, children[], slot{}, ...}"), *Where);
    }
    if (++InOutCount > MaxWidgetTreeNodes)
    {
        return FString::Printf(TEXT("the tree holds more than %d widgets; build it in parts (parentSlot)"), MaxWidgetTreeNodes);
    }
    const FString Unknown = WidgetTreeUnknownKey(Node, WidgetTreeNodeKeys());
    if (!Unknown.IsEmpty())
    {
        return FString::Printf(TEXT("%s has an unknown field '%s'; a node takes %s"), *Where, *Unknown,
                               *FString::Join(WidgetTreeNodeKeys(), TEXT(", ")));
    }
    if (GetJsonStringField(Node, TEXT("type")).IsEmpty() || GetJsonStringField(Node, TEXT("name")).IsEmpty())
    {
        return FString::Printf(TEXT("%s needs a type (a UMG class short name: CanvasPanel, Border, VerticalBox, ")
                               TEXT("HorizontalBox, Overlay, TextBlock, Image, ProgressBar ...) and a name"), *Where);
    }
    // Values the props would otherwise read as their default without a word (a misspelt visibility as Visible).
    const FString Type = GetJsonStringField(Node, TEXT("type"));
    if (!McpSpecWidgetClass(Type))
    {
        return FString::Printf(TEXT("%s type '%s' is not a concrete UMG widget class (CanvasPanel, Border, VerticalBox, "
                                    "TextBlock, Image, ProgressBar ...)"), *Where, *Type);
    }
    const FString VisibilityName = GetJsonStringField(Node, TEXT("visibility"));
    ESlateVisibility Visibility = ESlateVisibility::Visible;
    if (!VisibilityName.IsEmpty() && !TryParseVisibility(VisibilityName, Visibility))
    {
        return FString::Printf(TEXT("%s visibility '%s' is not Visible, Collapsed, Hidden, HitTestInvisible or "
                                    "SelfHitTestInvisible"), *Where, *VisibilityName);
    }
    const FString Justify = GetJsonStringField(Node, TEXT("justify"));
    if (!Justify.IsEmpty() && Justify != TEXT("left") && Justify != TEXT("center") && Justify != TEXT("right"))
    {
        return FString::Printf(TEXT("%s justify '%s' is not left, center or right"), *Where, *Justify);
    }
    const TSharedPtr<FJsonObject>* SlotSpec = nullptr;
    const FString SlotUnknown = Node->TryGetObjectField(TEXT("slot"), SlotSpec) ? WidgetTreeUnknownKey(*SlotSpec, WidgetTreeSlotKeys()) : FString();
    if (!SlotUnknown.IsEmpty())
    {
        return FString::Printf(TEXT("%s slot has an unknown field '%s'; a slot takes %s"), *Where, *SlotUnknown,
                               *FString::Join(WidgetTreeSlotKeys(), TEXT(", ")));
    }
    // A margin UMG cannot read would otherwise fail inside the build as a JSON type error, after widgets were added.
    FMargin Margin;
    for (const TCHAR* Field : {TEXT("padding"), TEXT("slotPadding")})
    {
        if (Node->HasField(Field) && !McpSpecMargin(Node->TryGetField(Field), Margin))
        {
            return FString::Printf(TEXT("%s %s is not a number, [all], [horizontal, vertical] or [left, top, right, bottom]"), *Where, Field);
        }
    }
    if (SlotSpec && (*SlotSpec)->HasField(TEXT("padding")) && !McpSpecMargin((*SlotSpec)->TryGetField(TEXT("padding")), Margin))
    {
        return FString::Printf(TEXT("%s slot padding is not a number, [all], [horizontal, vertical] or [left, top, right, bottom]"), *Where);
    }
    const FString Texture = GetJsonStringField(Node, TEXT("texture"));
    if (!Texture.IsEmpty() && !McpLoadSpecTexture(Texture))
    {
        return FString::Printf(TEXT("%s texture '%s' does not load as a Texture2D"), *Where, *Texture);
    }
    const FString Material = GetJsonStringField(Node, TEXT("material"));
    if (!Material.IsEmpty() && Type != TEXT("Image") && Type != TEXT("Border"))
    {
        return FString::Printf(TEXT("%s material is the brush of an Image or a Border, not of a %s"), *Where, *Type);
    }
    if (!Material.IsEmpty() && !McpLoadSpecMaterial(Material))
    {
        return FString::Printf(TEXT("%s material '%s' does not load as a material or material instance"), *Where, *Material);
    }
    const TArray<TSharedPtr<FJsonValue>>* Children = nullptr;
    if (!Node->TryGetArrayField(TEXT("children"), Children))
    {
        return Node->HasField(TEXT("children"))
            ? FString::Printf(TEXT("%s children must be an array of nodes"), *Where) : FString();
    }
    for (int32 Index = 0; Index < Children->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject>* Child = nullptr;
        const bool bObject = (*Children)[Index].IsValid() && (*Children)[Index]->TryGetObject(Child);
        const FString ChildWhere = FString::Printf(TEXT("%s.children[%d]"), *Where, Index);
        const FString Error = McpValidateWidgetTreeSpec(bObject ? *Child : nullptr, ChildWhere, InOutCount);
        if (!Error.IsEmpty())
        {
            return Error;
        }
    }
    return FString();
}

FString McpCheckSpecPlacement(UWidgetBlueprint* WidgetBP, const TSharedPtr<FJsonObject>& Spec, const FString& SlotName,
                              const TSharedPtr<FJsonObject>& Payload, FString& OutCode)
{
    UWidgetTree* Tree = WidgetBP->WidgetTree;
    TArray<FString> Names;
    McpCollectSpecNames(Spec, SlotName, Names);
    for (const FString& Name : Names)
    {
        if (Tree->FindWidget(FName(*Name)))
        {
            OutCode = TEXT("SLOT_EXISTS");
            return FString::Printf(TEXT("A widget named '%s' already exists in '%s'. Pick another slotName, or remove_widget the "
                                        "old one first."), *Name, *WidgetBP->GetName());
        }
    }
    const FString ParentSlot = ResolveParentSlotName(Payload);
    if (!ParentSlot.IsEmpty() && !Cast<UPanelWidget>(Tree->FindWidget(FName(*ParentSlot))))
    {
        OutCode = TEXT("PARENT_NOT_FOUND");
        return FString::Printf(TEXT("'%s' is not a panel in '%s'; parentSlot must name a panel widget (get_widget_info lists "
                                    "them)."), *ParentSlot, *WidgetBP->GetName());
    }
    return FString();
}
}

namespace WidgetAuthoringHandlers
{
bool HandleWidgetAuthoringTreeBuild(UEngineWireSubsystem& Subsystem, const FString& RequestId,
                                    const FString& SubAction, const TSharedPtr<FJsonObject>& Payload,
                                    TSharedPtr<FMcpBridgeWebSocket> Socket, TSharedPtr<FJsonObject> ResultJson)
{
    using namespace WidgetAuthoringHelpers;
    if (!SubAction.Equals(TEXT("add_widget_tree"), ESearchCase::IgnoreCase))
    {
        return false;
    }
    const TSharedPtr<FJsonObject>* TreeObject = nullptr;
    if (!Payload->TryGetObjectField(TEXT("tree"), TreeObject) || !TreeObject->IsValid())
    {
        Subsystem.SendAutomationError(Socket, RequestId,
            TEXT("tree is required: the root node {type, name, children[], slot{}, ...widget props}."), TEXT("MISSING_PARAMETER"));
        return true;
    }
    const FString WidgetPath = GetJsonStringField(Payload, TEXT("widgetPath"));
    if (WidgetPath.IsEmpty())
    {
        Subsystem.SendAutomationError(Socket, RequestId,
            TEXT("widgetPath is required: the Widget Blueprint to build the tree in."), TEXT("MISSING_PARAMETER"));
        return true;
    }
    UWidgetBlueprint* WidgetBP = LoadWidgetBlueprint(WidgetPath);
    if (!WidgetBP || !WidgetBP->WidgetTree)
    {
        Subsystem.SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("No Widget Blueprint at '%s'."), *WidgetPath), TEXT("NOT_FOUND"));
        return true;
    }
    int32 Count = 0;
    const FString SpecError = McpValidateWidgetTreeSpec(*TreeObject, TEXT("tree"), Count);
    if (!SpecError.IsEmpty())
    {
        Subsystem.SendAutomationError(Socket, RequestId, SpecError + TEXT(". Nothing was added."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const FString RootName = GetJsonStringField(*TreeObject, TEXT("name"));
    // dryRun: the checks made before any widget is added (types, properties, slots above; names and parent here).
    if (GetJsonBoolField(Payload, TEXT("dryRun"), false))
    {
        FString Code;
        if (const FString Refusal = McpCheckSpecPlacement(WidgetBP, *TreeObject, RootName, Payload, Code); !Refusal.IsEmpty())
        {
            Subsystem.SendAutomationError(Socket, RequestId, Refusal + TEXT(" Nothing was added."), Code);
            return true;
        }
        TArray<FString> Names;
        McpCollectSpecNames(*TreeObject, RootName, Names);
        TArray<TSharedPtr<FJsonValue>> WouldMake = McpHandlerUtils::ToJsonStringArray(Names);
        ResultJson->SetBoolField(TEXT("dryRun"), true);
        ResultJson->SetStringField(TEXT("widgetPath"), WidgetBlueprintPackagePath(WidgetBP));
        ResultJson->SetStringField(TEXT("slotName"), RootName);
        ResultJson->SetArrayField(TEXT("widgets"), WouldMake);
        ResultJson->SetNumberField(TEXT("widgetCount"), Count);
        Subsystem.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("add_widget_tree dryRun: the %d widgets "
            "pass every check made before one is added (types, properties, slots, names, parent). Nothing was added."), Count),
            ResultJson);
        return true;
    }
    TArray<UWidget*> Created;
    if (!McpAddSpecToWidget(Subsystem, RequestId, Socket, Payload, WidgetBP, *TreeObject, RootName, Created))
    {
        return true;
    }
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WidgetBP);
    FString ValidationError;
    if (!ValidateWidgetCreation(WidgetBP, RootName, ValidationError))
    {
        McpRollbackWidgetSpec(WidgetBP, Created);
        MarkWidgetBlueprintModifiedAndSave(WidgetBP);
        Subsystem.SendAutomationError(Socket, RequestId, ValidationError + TEXT(" The tree was removed again."), TEXT("ENGINE_ERROR"));
        return true;
    }
    CompileAndSaveWidgetBlueprint(WidgetBP, ResultJson); // every widget is a variable: give the generated class their properties
    TArray<TSharedPtr<FJsonValue>> Names;
    for (const UWidget* Widget : Created)
    {
        Names.Add(MakeShared<FJsonValueString>(Widget->GetName()));
    }
    ResultJson->SetStringField(TEXT("widgetPath"), WidgetBlueprintPackagePath(WidgetBP));
    ResultJson->SetStringField(TEXT("slotName"), RootName);
    ResultJson->SetArrayField(TEXT("widgets"), Names);
    ResultJson->SetNumberField(TEXT("widgetCount"), Created.Num());
    McpHandlerUtils::AddVerification(ResultJson, WidgetBP);
    Subsystem.SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("Added widget tree '%s' (%d widgets)"), *RootName, Created.Num()), ResultJson);
    return true;
}
}
