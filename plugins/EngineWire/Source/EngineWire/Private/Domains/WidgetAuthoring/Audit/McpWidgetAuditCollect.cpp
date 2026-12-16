// The visible widgets of a laid-out User Widget (audit_widget; see McpWidgetAudit.h).
#include "Domains/WidgetAuthoring/Audit/McpWidgetAudit.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetNavigation.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/CheckBox.h"
#include "Components/ComboBoxString.h"
#include "Components/EditableText.h"
#include "Components/EditableTextBox.h"
#include "Components/Image.h"
#include "Components/PanelWidget.h"
#include "Components/ProgressBar.h"
#include "Components/RetainerBox.h"
#include "Components/RichTextBlock.h"
#include "Components/ScrollBox.h"
#include "Components/Slider.h"
#include "Components/SpinBox.h"
#include "Components/TextBlock.h"
#include "Fonts/SlateFontInfo.h"
#include "Styling/SlateColor.h"

namespace McpWidgetAudit
{
namespace
{
EKind AuditKind(const UWidget* Widget)
{
    // Before the panel test: a button is a content widget, which is a panel.
    if (Widget->IsA<UButton>() || Widget->IsA<UCheckBox>() || Widget->IsA<USlider>() || Widget->IsA<USpinBox>() ||
        Widget->IsA<UComboBoxString>() || Widget->IsA<UEditableTextBox>() || Widget->IsA<UEditableText>())
    {
        return EKind::Interactive;
    }
    if (Widget->IsA<UTextBlock>() || Widget->IsA<URichTextBlock>())
    {
        return EKind::Text;
    }
    if (Widget->IsA<UImage>() || Widget->IsA<UProgressBar>())
    {
        return EKind::Image;
    }
    return Widget->IsA<UPanelWidget>() ? EKind::Panel : EKind::Other;
}

// Font and colour through reflection: members in 5.0, behind getters from 5.1, the property the same in every 5.x.
template <typename T>
const T* AuditProperty(const UObject* Object, const TCHAR* Name)
{
    const FStructProperty* Property = CastField<FStructProperty>(Object->GetClass()->FindPropertyByName(Name));
    return Property && Property->Struct == T::StaticStruct() ? Property->ContainerPtrToValuePtr<T>(Object) : nullptr;
}

void AuditText(const UWidget* Widget, FItem& Item)
{
    if (const UTextLayoutWidget* Layout = Cast<UTextLayoutWidget>(Widget))
    {
        Item.bWraps = Layout->GetAutoWrapText();
    }
    if (const URichTextBlock* Rich = Cast<URichTextBlock>(Widget))
    {
        Item.Text = Rich->GetText().ToString(); // its look comes from a style table: judged from its pixels alone
        return;
    }
    const UTextBlock* Text = Cast<UTextBlock>(Widget);
    if (!Text)
    {
        return;
    }
    Item.Text = Text->GetText().ToString();
    Item.bTextBlock = true;
    if (const FSlateFontInfo* Font = AuditProperty<FSlateFontInfo>(Text, TEXT("Font")))
    {
        Item.FontSize = Font->Size;
        Item.bBold = Font->TypefaceFontName.ToString().Contains(TEXT("Bold"));
        Item.OutlineSize = float(Font->OutlineSettings.OutlineSize);
        Item.OutlineColor = Font->OutlineSettings.OutlineColor;
    }
    if (const FSlateColor* Color = AuditProperty<FSlateColor>(Text, TEXT("ColorAndOpacity")))
    {
        Item.bColorSet = Color->IsColorSpecified();
        Item.Color = Item.bColorSet ? Color->GetSpecifiedColor() : FLinearColor::White;
    }
}
void AuditNavigation(const UWidget* Widget, SWidget& Slate, const FString& Prefix, FItem& Item)
{
    Item.bFocusable = Slate.SupportsKeyboardFocus() && Widget->GetIsEnabled();
    const UWidgetNavigation* Navigation = Widget->Navigation;
    if (!Navigation)
    {
        return;
    }
    const FWidgetNavigationData* Data[4] = {&Navigation->Left, &Navigation->Right, &Navigation->Up, &Navigation->Down};
    for (int32 Direction = 0; Direction < 4; ++Direction)
    {
        const EUINavigationRule Rule = Data[Direction]->Rule;
        Item.Nav[Direction] = Rule == EUINavigationRule::Explicit ? TEXT("explicit") : Rule == EUINavigationRule::Wrap ? TEXT("wrap")
                            : Rule == EUINavigationRule::Stop ? TEXT("stop") : Rule == EUINavigationRule::Escape || Rule == EUINavigationRule::Invalid ? TEXT("") : TEXT("custom");
        Item.NavTo[Direction] = Data[Direction]->WidgetToFocus.IsNone() ? FString() : Prefix + Data[Direction]->WidgetToFocus.ToString();
    }
}

// One User Widget's tree into Items. A visible nested User Widget's own tree follows its item: ForEachWidget visits
// panel children and named-slot content, never that tree, so a button widget used five times was five opaque boxes.
// Its items are named 'Outer.Inner' (an object name holds no dot, so arrange_widgets' lookups by name meet only the
// Blueprint's own widgets) and their ancestors go on from the nested widget's item.
void CollectTree(const UUserWidget& Widget, const FString& Prefix, int32 OwnerItem, TArray<FItem>& Items, TArray<FString>* Hidden)
{
    TMap<const UWidget*, int32> Seen; // each widget's item, INDEX_NONE for one not shown
    if (!Widget.WidgetTree)
    {
        return;
    }
    // Parents come before their children (pre-order), so a child finds its parent's item.
    Widget.WidgetTree->ForEachWidget([&](UWidget* Child)
    {
        const int32* ParentItem = !Child ? nullptr : Child->GetParent() ? Seen.Find(Child->GetParent())
                                                   : OwnerItem != INDEX_NONE ? &OwnerItem : nullptr;
        const TSharedPtr<SWidget> Slate = Child ? Child->GetCachedWidget() : nullptr;
        const bool bShownParent = !ParentItem || *ParentItem != INDEX_NONE;
        if (!Child || !Slate.IsValid() || !bShownParent || !Slate->GetVisibility().IsVisible() || Child->GetRenderOpacity() <= 0.f)
        {
            // The top of each hidden part is named: a menu whose panels show only at runtime read "no findings".
            if (Hidden && Child && Slate.IsValid() && bShownParent)
            {
                Hidden->Add(Prefix + Child->GetName());
            }
            Seen.Add(Child, INDEX_NONE);
            return;
        }
        FItem Item;
        Item.Name = Prefix + Child->GetName();
        Item.Kind = AuditKind(Child);
        const FGeometry& Geometry = Child->GetPaintSpaceGeometry();
        const FSlateRect Box = Geometry.GetLayoutBoundingRect();
        Item.Rect = FBox2D(FVector2D(Box.Left, Box.Top), FVector2D(Box.Right, Box.Bottom));
        Item.Local = FVector2D(Geometry.GetLocalSize());
        Item.Desired = FVector2D(Slate->GetDesiredSize());
        if (ParentItem)
        {
            const FItem& Parent = Items[*ParentItem];
            Item.Ancestors.Add(*ParentItem);
            Item.Ancestors.Append(Parent.Ancestors);
            Item.bScrolled = Parent.bScrolled || Cast<UScrollBox>(Child->GetParent()) != nullptr;
            Item.bRetained = Parent.bRetained || Cast<URetainerBox>(Child->GetParent()) != nullptr;
        }
        AuditText(Child, Item);
        AuditNavigation(Child, *Slate, Prefix, Item);
        const FString Name = Item.Name;
        const int32 Index = Items.Add(MoveTemp(Item));
        Seen.Add(Child, Index);
        if (const UUserWidget* Nested = Cast<UUserWidget>(Child))
        {
            CollectTree(*Nested, Name + TEXT("."), Index, Items, Hidden);
        }
    });
}
} // namespace

TArray<FItem> Collect(UUserWidget& Widget, TArray<FString>* OutHidden)
{
    TArray<FItem> Items;
    CollectTree(Widget, FString(), INDEX_NONE, Items, OutHidden);
    return Items;
}
} // namespace McpWidgetAudit
