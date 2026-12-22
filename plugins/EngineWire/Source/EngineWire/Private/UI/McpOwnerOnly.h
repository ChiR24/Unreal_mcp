#pragma once

#include "CoreMinimal.h"
#include "EngineWireSettings.h"
#include "IDetailsView.h"
#include "PropertyPath.h"
#include "Widgets/SWidget.h"

// What only the owner may press in the editor: EngineWire's own settings pages (its tokens and switches), the Connect AI
// Apps panel (one click there opens this editor to the internet) and the notifications that let an app or a consent
// window in. simulate_input asks Holds before it sends a click or a key press to an editor window, so no tool call can
// answer for the owner.
namespace McpOwnerOnly
{
/** SetTag this on a widget whose controls are the owner's alone. */
inline const FName Tag(TEXT("EngineWireOwnerOnly"));

inline constexpr const TCHAR* Refused = TEXT("Only the user may press that control (EngineWire's own settings, or a list ")
	TEXT("that shows them, Connect AI Apps, or an approval EngineWire asks for), so nothing was sent. Ask them to press it.");

/** Whether Widget lies in a tagged widget, or in a details panel that shows a setting of EngineWire's. Project Settings
 *  keeps every page's object in one panel and shows the page chosen, so what it holds says nothing: what it shows does. */
inline bool Holds(TSharedPtr<SWidget> Widget)
{
	for (; Widget.IsValid(); Widget = Widget->GetParentWidget())
	{
		if (Widget->GetTag() == Tag)
		{
			return true;
		}
		if (Widget->GetType() != TEXT("SDetailsView"))
		{
			continue;
		}
		for (const FPropertyPath& Shown : StaticCastSharedPtr<IDetailsView>(Widget)->GetPropertiesInOrderDisplayed())
		{
			const FProperty* Property = Shown.GetNumProperties() > 0 ? Shown.GetRootProperty().Property.Get() : nullptr;
			const UClass* Page = Property ? Property->GetOwnerClass() : nullptr;
			if (Page && Page->IsChildOf<UDeveloperSettings>() && UEngineWireSettings::IsAutomationTarget(Page->GetPathName(), Page))
			{
				return true;
			}
		}
	}
	return false;
}
}
