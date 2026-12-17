// McpResourceBridgeContent.h
// Socket-thread read body for ue://automation-bridge: transport status (the
// plugin's settings, readiness flags, in-flight counter), never editor state.
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

namespace McpResourceBridge
{
	/** A caller held to content paths (bCallerHeld) is given no in-flight count and no session summary: they count
	 *  every caller's requests. */
	TSharedRef<FJsonObject> BuildAutomationBridgeData(bool bCallerHeld);
}
