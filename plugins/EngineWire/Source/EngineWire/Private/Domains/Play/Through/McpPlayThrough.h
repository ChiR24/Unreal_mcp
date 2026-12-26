// McpPlayThrough.h: control_editor play_through. The running game is played with nothing but held and tapped keys, as
// somebody does who does not know it, and the answer says where that stops getting anywhere: what the player stood against,
// what was on the screen, how often the game put them back, with a picture of each place. A scripted test knows the way, so
// it never shows such a place.
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpPlayThrough
{
/** Answers once seconds of play are over, the player has stood still for giveUpSeconds, or Play ends. */
bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpPlayThrough
