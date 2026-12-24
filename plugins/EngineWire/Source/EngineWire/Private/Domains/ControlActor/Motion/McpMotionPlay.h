#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Templates/Function.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// startPlay (S12's Play that rides on the call): sample_motion with no Play running starts one, runs once it has begun,
// and ends it after the run, so one call plays, judges and stops; a Play already running is used and left running.
// Run is the handler entered again once play has begun; a refusal it sends before its run takes the Play over ends it.
void McpSampleMotionInOwnPlay(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
                              TFunction<void()> Run);

// Right after Play begins, or when a menu's button opens a level, the player has no pawn for some frames, and a run of
// PlayerPawn sent then was refused. Waits for the pawn (spawnWaitSeconds, by the clock on the wall: the level may change
// meanwhile) and hands Run the payload naming it; with none by then it answers ACTOR_NOT_FOUND itself. False, and nothing
// waited for, for any other name and for a caller held to some folders: the wait looks from outside its request.
bool McpSampleMotionWhenPawnComes(UEngineWireSubsystem* Self, const FString& RequestId, const FString& ActorName,
                                  const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket,
                                  TFunction<void(const TSharedPtr<FJsonObject>&)> Run);

// True once for a request whose Play McpSampleMotionInOwnPlay started: its run ends that Play when it ends.
bool McpMotionTakeOwnPlay(const FString& RequestId);

// End the Play this server started for a run, then Then(whether it ended within 20 s), so the reply never comes while
// the play world still runs and the next edit lands in it.
void McpEndOwnPlayThen(TFunction<void(bool)> Then);
