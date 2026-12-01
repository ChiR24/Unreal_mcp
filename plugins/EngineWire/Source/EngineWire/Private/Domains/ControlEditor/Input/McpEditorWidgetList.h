#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class UUserWidget;
class UWidget;

// The user widgets a PIE player can actually see: in the play world, and added to the viewport, nested in a panel of
// one that is, or shown by a widget component.
TArray<UUserWidget *> LiveUserWidgetsForMcp();

// The widgets simulate_input drives: buttons, check boxes, sliders and text fields.
bool IsDrivableWidgetForMcp(const UWidget *Widget);

// How widget_list names a user widget, and how widget_click is told which one.
FString OwnerLabelForMcp(const UUserWidget *Owner);

// simulate_input widget_list: every live user widget with its drivable children and texts.
bool ListLiveWidgetsForMcp(const TSharedPtr<FJsonObject> &Resp, FString &Message);
