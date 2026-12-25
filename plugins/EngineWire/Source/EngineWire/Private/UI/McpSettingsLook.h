#pragma once

#include "CoreMinimal.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "UObject/UnrealType.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

// How EngineWire's settings page looks: cards that hang on a wire each, green while that way into the editor is open.
// Every colour is one of the editor theme's, so a theme of the user's own carries over.
namespace McpSettingsLook
{
inline TSharedRef<STextBlock> Title(const TAttribute<FText>& Text)
{
	return SNew(STextBlock).Text(Text).AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle("Bold", 13))
		.ColorAndOpacity(FStyleColors::ForegroundHover);
}

inline TSharedRef<STextBlock> Words(const TAttribute<FText>& Text)
{
	// An address is one long word: broken where the card ends, never cut off there.
	return SNew(STextBlock).Text(Text).AutoWrapText(true).WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping)
		.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10));
}

inline TSharedRef<STextBlock> Quiet(const TAttribute<FText>& Text)
{
	const TSharedRef<STextBlock> Block = Words(Text);
	Block->SetColorAndOpacity(FSlateColor::UseSubduedForeground());
	return Block;
}

inline TAttribute<EVisibility> ShownIf(TFunction<bool()> Test)
{
	return TAttribute<EVisibility>::CreateLambda([Test]() { return Test() ? EVisibility::Visible : EVisibility::Collapsed; });
}

/** The on/off switch of a setting, whose name and tooltip it shows: a check box drawn as a knob on a track, so the keyboard
 *  works it as any check box. */
inline TSharedRef<SWidget> Switch(const FProperty* Setting, TFunction<bool()> Get, TFunction<void(bool)> Set)
{
	static const FSlateRoundedBoxBrush Off(FStyleColors::Hover, 10.f), OffHovered(FStyleColors::Hover2, 10.f), On(FStyleColors::AccentGreen, 10.f);
	static const FSlateRoundedBoxBrush Knob(FStyleColors::White, 7.f);
	static const FCheckBoxStyle Track = FCheckBoxStyle().SetCheckBoxType(ESlateCheckBoxType::ToggleButton).SetPadding(FMargin(3.f))
		.SetUncheckedImage(Off).SetUncheckedHoveredImage(OffHovered).SetUncheckedPressedImage(OffHovered)
		.SetCheckedImage(On).SetCheckedHoveredImage(On).SetCheckedPressedImage(On);
	return SNew(SCheckBox)
		.Style(&Track)
		.AccessibleText(Setting->GetDisplayNameText())
		.ToolTipText(FText::Format(INVTEXT("{0}\n\n{1}"), Setting->GetDisplayNameText(), Setting->GetToolTipText()))
		.IsChecked_Lambda([Get]() { return Get() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
		.OnCheckStateChanged_Lambda([Set](ECheckBoxState State) { Set(State == ECheckBoxState::Checked); })
		[
			SNew(SBox).WidthOverride(32.f).HeightOverride(14.f)
			.Padding_Lambda([Get]() { return Get() ? FMargin(18.f, 0.f, 0.f, 0.f) : FMargin(0.f, 0.f, 18.f, 0.f); })
			[ SNew(SImage).Image(&Knob) ]
		];
}

/** One way in. Live: whether it is open now, which lights its wire. Corner stands at the right of the name. */
inline TSharedRef<SWidget> Card(const FText& Name, const FText& ForWhom, TFunction<bool()> Live, const TSharedRef<SWidget>& Corner,
	const TSharedRef<SWidget>& Body)
{
	static const FSlateRoundedBoxBrush Face(FStyleColors::Header, 8.f, FStyleColors::Dropdown, 1.f);
	static const FSlateRoundedBoxBrush Plug(FStyleColors::White, 5.f);
	const auto Wire = [Live]() { return Live() ? FStyleColors::AccentGreen : FStyleColors::Hover; };
	return SNew(SOverlay)
		+ SOverlay::Slot().Padding(0.f, 22.f, 0.f, 0.f)
		[
			SNew(SBorder).BorderImage(&Face).Padding(FMargin(18.f, 16.f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()[ Title(Name) ]
						+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)[ Quiet(ForWhom) ]
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top)[ Corner ]
				]
				+ SVerticalBox::Slot().FillHeight(1.f).Padding(0.f, 14.f, 0.f, 0.f)[ Body ]
			]
		]
		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(37.f, 0.f, 0.f, 0.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
			[
				SNew(SBox).WidthOverride(3.f).HeightOverride(18.f)
				[ SNew(SImage).Image(FAppStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity_Lambda(Wire) ]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBox).WidthOverride(10.f).HeightOverride(10.f)
				[ SNew(SImage).Image(&Plug).ColorAndOpacity_Lambda(Wire) ]
			]
		];
}
}
