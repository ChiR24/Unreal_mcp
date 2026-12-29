// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// For a call that writes now and answers in a later bracket of its own (a proof made off the game thread): what this
// bracket's reply would have said of the changes, put into Result while it can still be seen: the placement and content
// checks on the actors they changed, and changedPackages, which the reply judges (McpValidateDelta). The engine's warnings and the
// undo steps carry over by themselves (UEngineWireSubsystem::RunLatentReply). Called inside the bracket, after the writes.
ENGINEWIRE_API void McpKeepForLaterReply(const FString& RequestId, const TSharedPtr<FJsonObject>& Result);

namespace EngineWire
{
// What the editor works on from now, for whoever asks off the game thread (DescribeEditorWork); an empty Action: nothing.
void SetInFlightAction(const FString& RequestId, const FString& Action);
}
