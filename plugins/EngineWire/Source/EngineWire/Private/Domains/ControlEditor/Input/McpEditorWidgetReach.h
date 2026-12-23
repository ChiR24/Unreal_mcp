#pragma once

#include "CoreMinimal.h"

class UWidget;

// Shown to the player: the widget and every panel holding it are visible, those that hold its user widget too (a list
// row made of its own Blueprint). IsVisible alone read a button inside a Collapsed row as visible, so widget_list listed
// it and widget_click pressed what no player could see.
bool ShownForMcp(const UWidget *Widget);

// Open to the player's press: the widget and every panel holding it, as above, are enabled. Slate disables what a
// disabled panel holds, while the widget itself still reads enabled.
bool EnabledForMcp(const UWidget *Widget);

// The text fields a player types into (EditableTextBox, EditableText, MultiLineEditableTextBox), read and typed into by
// simulate_input widget_list and widget_click: a chat box or a name field a game reads.
bool IsTextFieldForMcp(const UWidget *Widget);

// The field's current text; false for a widget that is no text field.
bool ReadTextFieldForMcp(const UWidget *Widget, FString &OutText);

// Types Text into the field as a player would, then commits it as Enter does: OnTextChanged, then OnTextCommitted.
bool TypeIntoTextFieldForMcp(UWidget *Widget, const FText &Text);
