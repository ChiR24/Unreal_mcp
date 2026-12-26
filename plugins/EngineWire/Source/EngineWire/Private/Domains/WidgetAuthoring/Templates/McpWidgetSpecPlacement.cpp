#include "Domains/WidgetAuthoring/Templates/McpWidgetSpec.h"

#include "Animation/WidgetAnimation.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/GridSlot.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/UniformGridSlot.h"
#include "Components/VerticalBoxSlot.h"
#include "Domains/WidgetAuthoring/Layout/McpWidgetSlotAlignment.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetAnimKeys.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetBPLoading.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetTreeMutation.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "EngineWireSubsystem.h"
#include "Misc/PackageName.h"
#include "MovieScene.h"
#include "UObject/Package.h"
#include "WidgetBlueprint.h"

namespace WidgetAuthoringHelpers
{
namespace
{
bool SlotNumbers(const TSharedPtr<FJsonObject>& SlotSpec, const TCHAR* Key, int32 Count, TArray<double>& Out)
{
    Out.Reset();
    const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
    if (!SlotSpec->TryGetArrayField(Key, Values) || Values->Num() != Count)
    {
        return false;
    }
    for (const TSharedPtr<FJsonValue>& Value : *Values)
    {
        Out.Add(Value->AsNumber());
    }
    return true;
}

void ApplyCanvasSpec(UCanvasPanelSlot* Canvas, const TSharedPtr<FJsonObject>& SlotSpec)
{
    TArray<double> V;
    if (SlotNumbers(SlotSpec, TEXT("anchors"), 4, V)) { Canvas->SetAnchors(FAnchors(V[0], V[1], V[2], V[3])); }
    if (SlotNumbers(SlotSpec, TEXT("alignment"), 2, V)) { Canvas->SetAlignment(FVector2D(V[0], V[1])); }
    if (SlotNumbers(SlotSpec, TEXT("offsets"), 4, V)) { Canvas->SetOffsets(FMargin(V[0], V[1], V[2], V[3])); }
    if (SlotNumbers(SlotSpec, TEXT("position"), 2, V)) { Canvas->SetPosition(FVector2D(V[0], V[1])); }
    if (SlotNumbers(SlotSpec, TEXT("size"), 2, V)) { Canvas->SetSize(FVector2D(V[0], V[1])); }
    bool bAutoSize = false;
    if (SlotSpec->TryGetBoolField(TEXT("autoSize"), bAutoSize)) { Canvas->SetAutoSize(bAutoSize); }
    double ZOrder = 0.0;
    if (SlotSpec->TryGetNumberField(TEXT("z"), ZOrder)) { Canvas->SetZOrder(static_cast<int32>(ZOrder)); }
}
}

void McpApplySpecSlot(UWidget* Widget, const TSharedPtr<FJsonObject>& SlotSpec)
{
    UPanelSlot* Slot = Widget ? Widget->Slot : nullptr;
    if (!Slot || !SlotSpec.IsValid())
    {
        return;
    }
    if (UCanvasPanelSlot* Canvas = Cast<UCanvasPanelSlot>(Slot))
    {
        ApplyCanvasSpec(Canvas, SlotSpec);
        return;
    }
    FStructProperty* PaddingProp = FindFProperty<FStructProperty>(Slot->GetClass(), TEXT("Padding"));
    if (PaddingProp && PaddingProp->Struct == TBaseStructure<FMargin>::Get() && SlotSpec->HasField(TEXT("padding")))
    {
        McpSpecMargin(SlotSpec->TryGetField(TEXT("padding")), *PaddingProp->ContainerPtrToValuePtr<FMargin>(Slot));
        McpWidgetSlotAlignment::NotifySlotChanged(Slot, TEXT("Padding")); // a Border draws by its own copy
    }
    uint8 Align = 0;
    FString AlignName;
    if (McpWidgetSlotAlignment::ResolveAlignmentValue(SlotSpec->TryGetField(TEXT("hAlign")), Align, AlignName, true))
    {
        McpWidgetSlotAlignment::WriteAlignmentProperty(Slot, TEXT("HorizontalAlignment"), Align);
    }
    if (McpWidgetSlotAlignment::ResolveAlignmentValue(SlotSpec->TryGetField(TEXT("vAlign")), Align, AlignName, false))
    {
        McpWidgetSlotAlignment::WriteAlignmentProperty(Slot, TEXT("VerticalAlignment"), Align);
    }
    double Fill = 0.0;
    if (SlotSpec->TryGetNumberField(TEXT("fill"), Fill))
    {
        FSlateChildSize Size(ESlateSizeRule::Fill);
        Size.Value = static_cast<float>(Fill);
        if (UHorizontalBoxSlot* HSlot = Cast<UHorizontalBoxSlot>(Slot)) { HSlot->SetSize(Size); }
        if (UVerticalBoxSlot* VSlot = Cast<UVerticalBoxSlot>(Slot)) { VSlot->SetSize(Size); }
    }
    if (UUniformGridSlot* Grid = Cast<UUniformGridSlot>(Slot))
    {
        Grid->SetRow(static_cast<int32>(GetJsonNumberField(SlotSpec, TEXT("row"), 0.0)));
        Grid->SetColumn(static_cast<int32>(GetJsonNumberField(SlotSpec, TEXT("column"), 0.0)));
    }
    // A GridPanel's child (add_panel_widget makes GridPanels) kept cell 0,0.
    if (UGridSlot* Grid = Cast<UGridSlot>(Slot))
    {
        Grid->SetRow(static_cast<int32>(GetJsonNumberField(SlotSpec, TEXT("row"), 0.0)));
        Grid->SetColumn(static_cast<int32>(GetJsonNumberField(SlotSpec, TEXT("column"), 0.0)));
    }
    Slot->SynchronizeProperties();
}

bool McpAddSpecToWidget(UEngineWireSubsystem& Subsystem, const FString& RequestId,
                        TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload,
                        UWidgetBlueprint* WidgetBP, const TSharedPtr<FJsonObject>& Spec,
                        const FString& SlotName, TArray<UWidget*>& OutCreated)
{
    UWidgetTree* Tree = WidgetBP->WidgetTree;
    FString Code;
    if (const FString Refusal = McpCheckSpecPlacement(WidgetBP, Spec, SlotName, Payload, Code); !Refusal.IsEmpty())
    {
        Subsystem.SendAutomationError(Socket, RequestId, Refusal, Code);
        return false;
    }
    const FString ParentSlot = ResolveParentSlotName(Payload);
    const TSharedPtr<FJsonObject>* SlotSpec = nullptr;
    const bool bPlaced = Spec->TryGetObjectField(TEXT("slot"), SlotSpec) ||
                         (Payload.IsValid() && (Payload->HasField(TEXT("positionX")) || Payload->HasField(TEXT("positionY")) ||
                                                Payload->HasField(TEXT("sizeX")) || Payload->HasField(TEXT("sizeY"))));
    FString Error;
    UWidget* Root = McpBuildWidgetSpec(WidgetBP, Spec, SlotName, OutCreated, Error);
    UWidget* CreatedRoot = nullptr;
    if (Root && ParentSlot.IsEmpty() && !Tree->RootWidget && (bPlaced || !Root->IsA<UCanvasPanel>()))
    {
        // A composite seated as the root would stretch across the whole screen. A canvas with no place of its own is that
        // root: it got a second canvas around it, laid out and drawn for nothing.
        Tree->RootWidget = CreatedRoot = CreateAndRegisterWidget<UCanvasPanel>(WidgetBP, Tree, TEXT("RootCanvas"));
    }
    if (!Root || !SafeAddWidgetToTree(WidgetBP, Root, ParentSlot))
    {
        // The canvas made for this call goes too: left behind, the next save wrote a stray root.
        // Rollback runs last-to-first, so the root canvas, first in the list, goes after its children.
        TArray<UWidget*> Undo{CreatedRoot};
        Undo.Append(OutCreated);
        McpRollbackWidgetSpec(WidgetBP, Undo);
        OutCreated.Reset();
        Subsystem.SendAutomationError(Socket, RequestId, Error.IsEmpty()
            ? FString::Printf(TEXT("could not seat '%s' in '%s'"), *SlotName, *WidgetBP->GetName()) : Error,
            TEXT("TREE_ERROR"));
        return false;
    }
    if (SlotSpec)
    {
        McpApplySpecSlot(Root, *SlotSpec);
    }
    // The layout is all the root canvas holds, whether made here or by create_widget: the default 100x30 slot at the
    // top-left left its anchored children (a centred card, a full-screen dim) laid out against a 100x30 box.
    else if (UCanvasPanelSlot* Fill = !bPlaced && Root->GetParent() && Root->GetParent() == Tree->RootWidget &&
             Root->GetParent()->GetChildrenCount() == 1 ? Cast<UCanvasPanelSlot>(Root->Slot) : nullptr)
    {
        Fill->SetAnchors(FAnchors(0.f, 0.f, 1.f, 1.f));
        Fill->SetOffsets(FMargin(0.f));
    }
    ApplyPlacement(Payload, Root);
    return true;
}

UWidgetBlueprint* McpCreateTemplateWidgetBlueprint(UEngineWireSubsystem& Subsystem,
                                                   const FString& RequestId,
                                                   TSharedPtr<FMcpBridgeWebSocket> Socket,
                                                   const TSharedPtr<FJsonObject>& Payload,
                                                   const TCHAR* DefaultName, UClass* ParentClass)
{
    const FString Name = GetJsonStringField(Payload, TEXT("name"), DefaultName);
    const FString PathArg = GetJsonStringField(Payload, TEXT("path"));
    const FString RawFolder = PathArg.IsEmpty() ? GetJsonStringField(Payload, TEXT("folder"), TEXT("/Game/UI")) : PathArg;
    const FString Folder = SanitizeProjectRelativePath(RawFolder);
    FText NameProblem;
    if (Folder.IsEmpty() || Name.IsEmpty() || !FName(*Name).IsValidObjectName(NameProblem))
    {
        Subsystem.SendAutomationError(Socket, RequestId,
            Folder.IsEmpty() ? McpPathRefusalMessage(TEXT("path"), RawFolder)
                             : FString::Printf(TEXT("'%s' in '%s' is not a usable asset name and folder."), *Name, *RawFolder),
            TEXT("INVALID_PATH"));
        return nullptr;
    }
    const FString PackagePath = Folder / Name;
    // The folder may be the /Game/UI default, chosen after the gate looked at a widgetPath this ignores.
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(PackagePath))
    {
        Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(
            TEXT("%s is outside the caller's allowed paths; pass path or folder inside them."), *PackagePath), TEXT("PATH_NOT_PERMITTED"));
        return nullptr;
    }
    if (FindObject<UWidgetBlueprint>(nullptr, *(PackagePath + TEXT(".") + Name)) ||
        FPackageName::DoesPackageExist(PackagePath))
    {
        Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(
            TEXT("'%s' already exists. Templates build a new Widget Blueprint; pick another name, or delete the old asset first."),
            *PackagePath), TEXT("ALREADY_EXISTS"));
        return nullptr;
    }
    UPackage* Package = McpCreatePackageOrNull(PackagePath);
    UWidgetBlueprint* WidgetBP = Package ? Cast<UWidgetBlueprint>(FKismetEditorUtilities::CreateBlueprint(
        ParentClass ? ParentClass : UUserWidget::StaticClass(), Package, FName(*Name), BPTYPE_Normal,
        UWidgetBlueprint::StaticClass(), UWidgetBlueprintGeneratedClass::StaticClass())) : nullptr;
    if (!WidgetBP || !WidgetBP->WidgetTree)
    {
        Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Could not create '%s'."), *PackagePath),
                                      TEXT("CREATION_ERROR"));
        return nullptr;
    }
    Package->MarkPackageDirty();
    FAssetRegistryModule::AssetCreated(WidgetBP);
    return WidgetBP;
}

UWidgetAnimation* McpAddOpacityAnimation(UWidgetBlueprint* WidgetBP, const FString& AnimationName, UWidget* Target,
                                         const TArray<FVector2D>& Keys)
{
    McpReleaseAnimationName(WidgetBP, FName(*AnimationName));
    if (!WidgetBP || !Target || Keys.Num() == 0 || FindWidgetAnimation(WidgetBP, AnimationName) ||
        FindObject<UObject>(WidgetBP, *AnimationName))
    {
        return nullptr;
    }
    // A last key past what the scene's tick rate holds (a fadeTime has no ceiling) makes no animation.
    FString EndError;
    UWidgetAnimation* Animation = McpCreateWidgetAnimation(WidgetBP, AnimationName, Keys.Last().X, EndError);
    if (!Animation)
    {
        return nullptr;
    }
    for (const FVector2D& Key : Keys)
    {
        TSharedPtr<FJsonObject> KeyPayload = MakeShared<FJsonObject>();
        KeyPayload->SetStringField(TEXT("trackType"), TEXT("opacity"));
        KeyPayload->SetNumberField(TEXT("time"), Key.X);
        KeyPayload->SetNumberField(TEXT("propertyValue"), Key.Y);
        FMcpWidgetKeyResult KeyResult;
        FString KeyError;
        FString KeyErrorCode;
        // A key that failed left an animation with no keys that the reply still named.
        if (!McpAuthorWidgetAnimationKey(WidgetBP, Animation, Target, KeyPayload, KeyResult, KeyError, KeyErrorCode))
        {
            McpRemoveWidgetAnimation(WidgetBP, AnimationName);
            return nullptr;
        }
    }
    return Animation;
}

void McpRemoveWidgetAnimation(UWidgetBlueprint* WidgetBP, const FString& AnimationName)
{
    RemoveWidgetAnimation(WidgetBP, WidgetBP ? FindWidgetAnimation(WidgetBP, AnimationName) : nullptr);
}

void McpBindSpecSlot(const TSharedPtr<FJsonObject>& Spec, const FString& SlotName)
{
    if (!Spec.IsValid())
    {
        return;
    }
    Spec->SetStringField(TEXT("name"), GetJsonStringField(Spec, TEXT("name")).Replace(TEXT("{slot}"), *SlotName));
    const TArray<TSharedPtr<FJsonValue>>* Children = nullptr;
    if (Spec->TryGetArrayField(TEXT("children"), Children))
    {
        for (const TSharedPtr<FJsonValue>& Child : *Children)
        {
            McpBindSpecSlot(Child->AsObject(), SlotName);
        }
    }
}

void McpCopyPayloadColor(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field,
                         const TSharedPtr<FJsonObject>& Node, const TCHAR* SpecField)
{
    if (!Node.IsValid() || !Payload.IsValid() || !Payload->HasField(Field))
    {
        return;
    }
    const FLinearColor Color = ExtractLinearColorField(Payload, Field, FLinearColor::White);
    TArray<TSharedPtr<FJsonValue>> Channels;
    for (const float Channel : { Color.R, Color.G, Color.B, Color.A })
    {
        Channels.Add(MakeShared<FJsonValueNumber>(Channel));
    }
    Node->SetArrayField(SpecField, Channels);
}
}
