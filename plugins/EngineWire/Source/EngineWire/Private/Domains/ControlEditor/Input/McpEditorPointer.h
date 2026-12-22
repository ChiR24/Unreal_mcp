#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// simulate_input mouse_click and mouse_move at the x and y the payload carries (desktop pixels; a running game takes
// a move in its own viewport's pixels). Slate delivers a pointer to whatever window lies at the point, or to the
// widget holding mouse capture, so for a caller held to paths a click goes through only when both lie inside its own
// Play viewport, and a move only when its game takes it: the editor's windows are kept from such a caller. Each
// returns false, sending nothing, with Message the withheld sentence, when it refused; otherwise fills the flags and
// Message. A click on a control that is the owner's alone (UI/McpOwnerOnly.h) is sent nowhere either: bSuccess stays
// false and Message says so.
bool SimulateMouseClickForMcp(const TSharedPtr<FJsonObject> &Payload, bool &bSuccess, bool &bHandledBySlate,
                              FString &Message);
bool SimulateMouseMoveForMcp(const TSharedPtr<FJsonObject> &Payload, bool &bSuccess, bool &bRoutedToPIE,
                             bool &bHandledByPIE, bool &bHandledBySlate, FString &Message);
