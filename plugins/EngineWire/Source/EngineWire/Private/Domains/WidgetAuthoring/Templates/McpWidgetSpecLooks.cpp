#include "Domains/WidgetAuthoring/Templates/McpWidgetSpec.h"

#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/CheckBox.h"
#include "Components/Image.h"
#include "Components/ProgressBar.h"
#include "Components/Slider.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Materials/MaterialInterface.h"

// A spec node's UI materials (a material or instance in the UI domain draws the whole widget: its shape, rim and
// gradient), so a game menu's controls are drawn by its own looks instead of flat tinted boxes. material is the brush
// of an Image or a Border, a Button's resting look, the track of a ProgressBar or a Slider and a CheckBox's unchecked
// look; hoverMaterial and pressedMaterial are a Button's, fillMaterial a ProgressBar's fill, thumbMaterial a Slider's
// handle and checkedMaterial a CheckBox's checked look.
namespace WidgetAuthoringHelpers
{
namespace
{
// Each material field, the widget types that draw it, and what it draws there.
struct FLookField
{
    const TCHAR* Field;
    const TCHAR* Owners;
    const TCHAR* Draws;
};
const FLookField LookFields[] = {
    {TEXT("material"), TEXT("Image, Border, Button, ProgressBar, Slider, CheckBox"),
     TEXT("an Image, a Border, a Button, a ProgressBar or Slider track or a CheckBox")},
    {TEXT("hoverMaterial"), TEXT("Button"), TEXT("a Button state")},
    {TEXT("pressedMaterial"), TEXT("Button"), TEXT("a Button state")},
    {TEXT("fillMaterial"), TEXT("ProgressBar"), TEXT("a ProgressBar's fill")},
    {TEXT("thumbMaterial"), TEXT("Slider"), TEXT("a Slider's thumb")},
    {TEXT("checkedMaterial"), TEXT("CheckBox"), TEXT("a CheckBox's checked look")}};

// A brush drawn by a UI material at a size; the tint reaches the material as its vertex colour.
FSlateBrush Look(UMaterialInterface* Material, const FLinearColor& Tint = FLinearColor::White, const FVector2D& Size = FVector2D::ZeroVector)
{
    FSlateBrush Brush;
    Brush.SetResourceObject(Material);
    Brush.DrawAs = ESlateBrushDrawType::Image;
    Brush.TintColor = FSlateColor(Tint);
    if (!Size.IsZero())
    {
        Brush.ImageSize = Size;
    }
    return Brush;
}

UMaterialInterface* Field(const TSharedPtr<FJsonObject>& Node, const TCHAR* Name)
{
    return McpLoadSpecMaterial(GetJsonStringField(Node, Name));
}

// The size the node gives its images (a slider's handle, a check box's look), or zero for the brush's own.
FVector2D NodeImageSize(const TSharedPtr<FJsonObject>& Node)
{
    const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
    return Node->TryGetArrayField(TEXT("imageSize"), Pair) && Pair->Num() == 2
        ? FVector2D((*Pair)[0]->AsNumber(), (*Pair)[1]->AsNumber()) : FVector2D::ZeroVector;
}

const FLinearColor PressedTint(0.8f, 0.8f, 0.8f, 1.0f);
const FLinearColor DisabledTint(0.55f, 0.55f, 0.55f, 0.6f);

// A state without a material of its own is told apart by the tint: pressed darker, disabled faded. A rounded-box
// style left on a button under a material drew the box instead.
void SetButtonLooks(UButton* Button, UMaterialInterface* Material, const TSharedPtr<FJsonObject>& Node)
{
    FButtonStyle Style = MCP_UBUTTON_GET_STYLE(Button);
    UMaterialInterface* Hover = Field(Node, TEXT("hoverMaterial"));
    UMaterialInterface* Press = Field(Node, TEXT("pressedMaterial"));
    Style.Normal = Look(Material);
    Style.Hovered = Look(Hover ? Hover : Material);
    Style.Pressed = Press ? Look(Press) : Look(Hover ? Hover : Material, PressedTint);
    Style.Disabled = Look(Material, DisabledTint);
    Button->SetStyle(Style);
}

// The fill colour multiplies the fill's look, so it is made white once the fill has a look.
void SetBarLooks(UProgressBar* Bar, UMaterialInterface* Track, UMaterialInterface* Fill)
{
    FProgressBarStyle Style = MCP_UPROGRESSBAR_GET_STYLE(Bar);
    if (Track)
    {
        Style.BackgroundImage = Look(Track);
    }
    if (Fill)
    {
        Style.FillImage = Look(Fill);
        Style.MarqueeImage = Look(Fill);
        Bar->SetFillColorAndOpacity(FLinearColor::White);
    }
    MCP_UPROGRESSBAR_SET_STYLE(Bar, Style);
}

// The track is drawn barThickness high (the style's own thickness when not given), the handle at imageSize.
void SetSliderLooks(USlider* Slider, UMaterialInterface* Track, UMaterialInterface* Thumb, const TSharedPtr<FJsonObject>& Node)
{
    FSliderStyle Style = MCP_USLIDER_GET_STYLE(Slider);
    if (Track)
    {
        Style.NormalBarImage = Look(Track);
        Style.HoveredBarImage = Style.NormalBarImage;
        Style.DisabledBarImage = Look(Track, DisabledTint);
        Slider->SetSliderBarColor(FLinearColor::White);
    }
    if (Thumb)
    {
        const FVector2D Size = NodeImageSize(Node);
        Style.NormalThumbImage = Look(Thumb, FLinearColor::White, Size);
        Style.HoveredThumbImage = Style.NormalThumbImage;
        Style.DisabledThumbImage = Look(Thumb, DisabledTint, Size);
        Slider->SetSliderHandleColor(FLinearColor::White);
    }
    double Thickness = 0.0;
    if (Node->TryGetNumberField(TEXT("barThickness"), Thickness))
    {
        Style.BarThickness = static_cast<float>(Thickness);
    }
    MCP_USLIDER_SET_STYLE(Slider, Style);
}

// A check box drawn as its look at imageSize (a switch, a tick box) beside its content; pressed reads darker.
void SetCheckLooks(UCheckBox* Check, UMaterialInterface* Off, UMaterialInterface* On, const TSharedPtr<FJsonObject>& Node)
{
    FCheckBoxStyle Style = MCP_UCHECKBOX_GET_STYLE(Check);
    const FVector2D Size = NodeImageSize(Node);
    Style.CheckBoxType = ESlateCheckBoxType::CheckBox;
    for (const TPair<UMaterialInterface*, FSlateBrush*>& Each :
         {TPair<UMaterialInterface*, FSlateBrush*>(Off, &Style.UncheckedImage), TPair<UMaterialInterface*, FSlateBrush*>(On, &Style.CheckedImage)})
    {
        if (Each.Key)
        {
            *Each.Value = Look(Each.Key, FLinearColor::White, Size);
        }
    }
    Style.UncheckedHoveredImage = Style.UncheckedImage;
    Style.UncheckedPressedImage = Off ? Look(Off, PressedTint, Size) : Style.UncheckedPressedImage;
    Style.CheckedHoveredImage = Style.CheckedImage;
    Style.CheckedPressedImage = On ? Look(On, PressedTint, Size) : Style.CheckedPressedImage;
    Style.UndeterminedImage = Style.UncheckedImage;
    Style.UndeterminedHoveredImage = Style.UncheckedImage;
    Style.UndeterminedPressedImage = Style.UncheckedPressedImage;
    MCP_UCHECKBOX_SET_STYLE(Check, Style);
}
}

FString McpCheckSpecLooks(const TSharedPtr<FJsonObject>& Node, const FString& Type, const FString& Where)
{
    for (const FLookField& Each : LookFields)
    {
        const FString Material = GetJsonStringField(Node, Each.Field);
        if (Material.IsEmpty())
        {
            continue;
        }
        TArray<FString> Owners;
        FString(Each.Owners).ParseIntoArray(Owners, TEXT(", "));
        if (!Owners.Contains(Type))
        {
            return FString::Printf(TEXT("%s %s is the brush of %s, not of a %s"), *Where, Each.Field, Each.Draws, *Type);
        }
        if (!McpLoadSpecMaterial(Material))
        {
            return FString::Printf(TEXT("%s %s '%s' does not load as a material or material instance"), *Where, Each.Field, *Material);
        }
    }
    // A Button's hover and pressed looks are drawn over its resting look, so a state named without one would be dropped.
    for (const TCHAR* State : {TEXT("hoverMaterial"), TEXT("pressedMaterial")})
    {
        if (!GetJsonStringField(Node, State).IsEmpty() && GetJsonStringField(Node, TEXT("material")).IsEmpty())
        {
            return FString::Printf(TEXT("%s %s needs material, the Button's resting look"), *Where, State);
        }
    }
    // Only a Slider's track has a thickness; on any other widget the number would be read by nothing.
    if (Node->HasField(TEXT("barThickness")) && Type != TEXT("Slider"))
    {
        return FString::Printf(TEXT("%s barThickness is a Slider track's height, not a %s's"), *Where, *Type);
    }
    return FString();
}

void McpApplySpecLooks(UWidget* Widget, const TSharedPtr<FJsonObject>& Node)
{
    UMaterialInterface* Material = Field(Node, TEXT("material"));
    if (Material)
    {
        if (UBorder* Border = Cast<UBorder>(Widget))
        {
            Border->SetBrush(Look(Material));
            Border->SetBrushColor(FLinearColor::White);
        }
        if (UImage* Image = Cast<UImage>(Widget))
        {
            Image->SetBrush(Look(Material));
        }
        if (UButton* Button = Cast<UButton>(Widget))
        {
            SetButtonLooks(Button, Material, Node);
        }
    }
    if (UProgressBar* Bar = Cast<UProgressBar>(Widget))
    {
        SetBarLooks(Bar, Material, Field(Node, TEXT("fillMaterial")));
    }
    if (USlider* Slider = Cast<USlider>(Widget))
    {
        SetSliderLooks(Slider, Material, Field(Node, TEXT("thumbMaterial")), Node);
    }
    UCheckBox* Check = Cast<UCheckBox>(Widget);
    UMaterialInterface* Checked = Field(Node, TEXT("checkedMaterial"));
    if (Check && (Material || Checked))
    {
        SetCheckLooks(Check, Material, Checked, Node);
    }
}
}
