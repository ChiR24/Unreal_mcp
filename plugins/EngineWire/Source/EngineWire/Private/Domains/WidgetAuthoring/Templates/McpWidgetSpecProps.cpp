#include "Domains/WidgetAuthoring/Templates/McpWidgetSpec.h"

#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/CheckBox.h"
#include "Components/ComboBoxString.h"
#include "Components/Image.h"
#include "Components/ProgressBar.h"
#include "Components/RichTextBlock.h"
#include "Components/SizeBox.h"
#include "Components/Slider.h"
#include "Components/TextBlock.h"
#include "Components/UniformGridPanel.h"
#include "Domains/WidgetAuthoring/McpWidgetPayload.h"
#include "Domains/WidgetAuthoring/Styling/McpWidgetImageSize.h"
#include "Domains/WidgetAuthoring/Styling/McpWidgetStyleColor.h"
#include "Engine/Texture2D.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Materials/MaterialInterface.h"

// The widget-level props of a widget spec node (see ...Spec.h); the tree walk and slots
// live in ...Spec.cpp and ...SpecPlacement.cpp.
namespace WidgetAuthoringHelpers
{
namespace
{
FMargin PropMargin(const TSharedPtr<FJsonValue>& Value)
{
    FMargin Margin(0.0f);
    McpSpecMargin(Value, Margin);
    return Margin;
}

bool PropPair(const TSharedPtr<FJsonObject>& Node, const TCHAR* Field, FVector2D& Out)
{
    const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
    if (!Node->TryGetArrayField(Field, Pair) || Pair->Num() != 2)
    {
        return false;
    }
    Out = FVector2D((*Pair)[0]->AsNumber(), (*Pair)[1]->AsNumber());
    return true;
}

FString ApplyTextProps(UTextBlock* Text, const TSharedPtr<FJsonObject>& Node)
{
    // Face, family, spacing and a copied style first: the size and outline then edit whichever font they left.
    TArray<TSharedPtr<FJsonValue>> Applied;
    FString FontError;
    if (!McpApplyTextFont(Text, Node, Applied, FontError))
    {
        return FontError;
    }
    double FontSize = 0.0;
    if (Node->TryGetNumberField(TEXT("fontSize"), FontSize))
    {
        FSlateFontInfo Font = McpTextBlockFont(Text);
        Font.Size = static_cast<int32>(FontSize);
        Text->SetFont(Font);
    }
    const FString Justify = GetJsonStringField(Node, TEXT("justify"));
    if (!Justify.IsEmpty())
    {
        Text->SetJustification(Justify == TEXT("center") ? ETextJustify::Center
                               : Justify == TEXT("right") ? ETextJustify::Right : ETextJustify::Left);
    }
    bool bWrap = false;
    if (Node->TryGetBoolField(TEXT("autoWrap"), bWrap))
    {
        Text->SetAutoWrapText(bWrap);
    }
    double Outline = 0.0;
    if (Node->TryGetNumberField(TEXT("outline"), Outline))
    {
        FSlateFontInfo Font = McpTextBlockFont(Text);
        Font.OutlineSettings.OutlineSize = static_cast<int32>(Outline);
        Font.OutlineSettings.OutlineColor = ExtractLinearColorField(Node, TEXT("outlineColor"), FLinearColor::Black);
        Text->SetFont(Font);
    }
    FVector2D Shadow;
    if (PropPair(Node, TEXT("shadowOffset"), Shadow))
    {
        Text->SetShadowOffset(Shadow);
        Text->SetShadowColorAndOpacity(ExtractLinearColorField(Node, TEXT("shadowColor"), FLinearColor(0.0f, 0.0f, 0.0f, 0.6f)));
    }
    return FString();
}

// A button drawn by UI materials: material at rest (and in any state not named), hoverMaterial and pressedMaterial when
// given. A state without its own material is told apart by the brush tint, which a UI material reads as its vertex
// colour: pressed darker, disabled faded. A rounded-box style left on a button under a material drew the box instead.
void SetButtonMaterials(UButton* Button, UMaterialInterface* Material, const TSharedPtr<FJsonObject>& Node)
{
    FButtonStyle Style = MCP_UBUTTON_GET_STYLE(Button);
    const auto Draw = [](FSlateBrush& Brush, UMaterialInterface* State, const FLinearColor& Tint) {
        Brush = FSlateBrush();
        Brush.SetResourceObject(State);
        Brush.DrawAs = ESlateBrushDrawType::Image;
        Brush.TintColor = FSlateColor(Tint);
    };
    UMaterialInterface* Hover = McpLoadSpecMaterial(GetJsonStringField(Node, TEXT("hoverMaterial")));
    UMaterialInterface* Press = McpLoadSpecMaterial(GetJsonStringField(Node, TEXT("pressedMaterial")));
    Draw(Style.Normal, Material, FLinearColor::White);
    Draw(Style.Hovered, Hover ? Hover : Material, FLinearColor::White);
    Draw(Style.Pressed, Press ? Press : Hover ? Hover : Material, Press ? FLinearColor::White : FLinearColor(0.8f, 0.8f, 0.8f, 1.0f));
    Draw(Style.Disabled, Material, FLinearColor(0.55f, 0.55f, 0.55f, 0.6f));
    Button->SetStyle(Style);
}

void ApplyPanelProps(UWidget* Widget, const TSharedPtr<FJsonObject>& Node)
{
    double Number = 0.0;
    USizeBox* Box = Cast<USizeBox>(Widget);
    if (Box && Node->TryGetNumberField(TEXT("width"), Number)) { Box->SetWidthOverride(static_cast<float>(Number)); }
    if (Box && Node->TryGetNumberField(TEXT("height"), Number)) { Box->SetHeightOverride(static_cast<float>(Number)); }
    if (Box && Node->TryGetNumberField(TEXT("maxHeight"), Number)) { Box->SetMaxDesiredHeight(static_cast<float>(Number)); }
    if (Node->HasField(TEXT("padding")))
    {
        if (UBorder* Border = Cast<UBorder>(Widget)) { Border->SetPadding(PropMargin(Node->TryGetField(TEXT("padding")))); }
        // A button keeps its content inset in its style, at rest and pressed alike, so the label does not jump.
        if (UButton* Button = Cast<UButton>(Widget))
        {
            FButtonStyle Style = MCP_UBUTTON_GET_STYLE(Button);
            Style.NormalPadding = PropMargin(Node->TryGetField(TEXT("padding")));
            Style.PressedPadding = Style.NormalPadding;
            Button->SetStyle(Style);
        }
    }
    UUniformGridPanel* Grid = Cast<UUniformGridPanel>(Widget);
    if (Grid && Node->HasField(TEXT("slotPadding")))
    {
        Grid->SetSlotPadding(PropMargin(Node->TryGetField(TEXT("slotPadding"))));
    }
    FVector2D MinSlot;
    if (Grid && PropPair(Node, TEXT("minSlotSize"), MinSlot))
    {
        Grid->SetMinDesiredSlotWidth(static_cast<float>(MinSlot.X));
        Grid->SetMinDesiredSlotHeight(static_cast<float>(MinSlot.Y));
    }
}

void ApplyInputProps(UWidget* Widget, const TSharedPtr<FJsonObject>& Node)
{
    double Number = 0.0;
    if (Node->TryGetNumberField(TEXT("percent"), Number))
    {
        if (UProgressBar* Bar = Cast<UProgressBar>(Widget)) { Bar->SetPercent(static_cast<float>(Number)); }
    }
    if (Node->TryGetNumberField(TEXT("value"), Number))
    {
        if (USlider* Slider = Cast<USlider>(Widget)) { Slider->SetValue(static_cast<float>(Number)); }
    }
    bool bChecked = false;
    if (Node->TryGetBoolField(TEXT("checked"), bChecked))
    {
        if (UCheckBox* Check = Cast<UCheckBox>(Widget)) { Check->SetIsChecked(bChecked); }
    }
    UComboBoxString* Combo = Cast<UComboBoxString>(Widget);
    const TArray<TSharedPtr<FJsonValue>>* Options = nullptr;
    if (Combo && Node->TryGetArrayField(TEXT("options"), Options))
    {
        for (const TSharedPtr<FJsonValue>& Option : *Options) { Combo->AddOption(Option->AsString()); }
        const FString Selected = GetJsonStringField(Node, TEXT("selected"));
        if (Options->Num() > 0) { Combo->SetSelectedOption(Selected.IsEmpty() ? (*Options)[0]->AsString() : Selected); }
    }
    // The combo's text colour is a construction-time property with no setter on every version.
    FStructProperty* Foreground = Combo ? FindFProperty<FStructProperty>(Combo->GetClass(), TEXT("ForegroundColor")) : nullptr;
    if (Foreground && Foreground->Struct == FSlateColor::StaticStruct() && Node->HasField(TEXT("foreground")))
    {
        *Foreground->ContainerPtrToValuePtr<FSlateColor>(Combo) = FSlateColor(ExtractLinearColorField(Node, TEXT("foreground"), FLinearColor::Black));
    }
}
}

bool McpSpecMargin(const TSharedPtr<FJsonValue>& Value, FMargin& Out)
{
    double Number = 0.0;
    if (Value.IsValid() && Value->TryGetNumber(Number))
    {
        Out = FMargin(static_cast<float>(Number));
        return true;
    }
    const TArray<TSharedPtr<FJsonValue>>* Parts = nullptr;
    if (!Value.IsValid() || !Value->TryGetArray(Parts) || (Parts->Num() != 1 && Parts->Num() != 2 && Parts->Num() != 4))
    {
        return false;
    }
    TArray<float> V;
    for (const TSharedPtr<FJsonValue>& Part : *Parts)
    {
        if (!Part.IsValid() || !Part->TryGetNumber(Number))
        {
            return false;
        }
        V.Add(static_cast<float>(Number));
    }
    Out = V.Num() == 1 ? FMargin(V[0]) : V.Num() == 2 ? FMargin(V[0], V[1]) : FMargin(V[0], V[1], V[2], V[3]);
    return true;
}

// material draws an Image, a Border or a Button (its four states); hoverMaterial and pressedMaterial are a Button's own
// and are drawn over its material, so a state named without material would be dropped unsaid.
FString McpValidateSpecMaterials(const TSharedPtr<FJsonObject>& Node, const FString& Where, const FString& Type)
{
    const bool bRest = !GetJsonStringField(Node, TEXT("material")).IsEmpty();
    for (const TCHAR* Field : {TEXT("material"), TEXT("hoverMaterial"), TEXT("pressedMaterial")})
    {
        const FString Material = GetJsonStringField(Node, Field);
        const bool bState = FCString::Strcmp(Field, TEXT("material")) != 0;
        if (Material.IsEmpty())
        {
            continue;
        }
        if (Type != TEXT("Button") && (bState || (Type != TEXT("Image") && Type != TEXT("Border"))))
        {
            return FString::Printf(TEXT("%s %s is the brush of %s, not of a %s"), *Where, Field,
                                   bState ? TEXT("a Button state") : TEXT("an Image, a Border or a Button"), *Type);
        }
        if (bState && !bRest)
        {
            return FString::Printf(TEXT("%s %s needs material, the Button's resting look"), *Where, Field);
        }
        if (!McpLoadSpecMaterial(Material))
        {
            return FString::Printf(TEXT("%s %s '%s' does not load as a material or material instance"), *Where, Field, *Material);
        }
    }
    return FString();
}

FString McpApplySpecWidgetProps(UWidget* Widget, const TSharedPtr<FJsonObject>& Node)
{
    FString Text;
    if (Node->TryGetStringField(TEXT("text"), Text))
    {
        if (UTextBlock* TextBlock = Cast<UTextBlock>(Widget)) { TextBlock->SetText(FText::FromString(Text)); }
        if (URichTextBlock* Rich = Cast<URichTextBlock>(Widget)) { Rich->SetText(FText::FromString(Text)); }
    }
    UTextBlock* TextBlock = Cast<UTextBlock>(Widget);
    const FString TextError = TextBlock ? ApplyTextProps(TextBlock, Node) : FString();
    if (!TextError.IsEmpty())
    {
        return TextError;
    }
    if (Node->HasField(TEXT("color")))
    {
        FString Ignored;
        McpApplyWidgetStyleColor(Widget, ExtractLinearColorField(Node, TEXT("color"), FLinearColor::White), Ignored);
    }
    double Number = 0.0;
    if (Node->TryGetNumberField(TEXT("radius"), Number))
    {
        // On a brush the outline rides with the rounding; on a text block outlineColor is the glyph outline.
        const FLinearColor Outline = TextBlock ? FLinearColor::Transparent
            : ExtractLinearColorField(Node, TEXT("outlineColor"), FLinearColor::Transparent);
        FString Ignored;
        McpApplyWidgetCornerRadius(Widget, static_cast<float>(Number), Outline,
                                   static_cast<float>(GetJsonNumberField(Node, TEXT("outlineWidth"), 0.0)), Ignored);
    }
    if (Node->TryGetNumberField(TEXT("opacity"), Number)) { Widget->SetRenderOpacity(static_cast<float>(Number)); }
    ESlateVisibility Visibility = ESlateVisibility::Visible;
    if (TryParseVisibility(GetJsonStringField(Node, TEXT("visibility")), Visibility)) { Widget->SetVisibility(Visibility); }
    ApplyPanelProps(Widget, Node);
    ApplyInputProps(Widget, Node);
    // A UI material draws the whole widget (its shape, rim and gradient), so it takes a plain image
    // brush in place of any rounded box; callers validated the path (McpLoadSpecMaterial).
    if (UMaterialInterface* Material = McpLoadSpecMaterial(GetJsonStringField(Node, TEXT("material"))))
    {
        FSlateBrush Brush;
        Brush.SetResourceObject(Material);
        Brush.DrawAs = ESlateBrushDrawType::Image;
        if (UBorder* Border = Cast<UBorder>(Widget)) { Border->SetBrush(Brush); Border->SetBrushColor(FLinearColor::White); }
        if (UImage* MaterialImage = Cast<UImage>(Widget)) { MaterialImage->SetBrush(Brush); }
        if (UButton* MaterialButton = Cast<UButton>(Widget)) { SetButtonMaterials(MaterialButton, Material, Node); }
    }
    UImage* Image = Cast<UImage>(Widget);
    FVector2D ImageSize;
    if (Image && PropPair(Node, TEXT("imageSize"), ImageSize))
    {
        McpSetImageSize(Image, ImageSize);
    }
    // Callers validate the path first (McpLoadSpecTexture), so a miss here cannot go unreported.
    UTexture2D* Texture = Image ? McpLoadSpecTexture(GetJsonStringField(Node, TEXT("texture"))) : nullptr;
    if (Texture)
    {
        Image->SetBrushFromTexture(Texture);
    }
    return FString();
}
}
