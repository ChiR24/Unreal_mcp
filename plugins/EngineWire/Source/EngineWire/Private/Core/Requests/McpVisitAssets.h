// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPath.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

/**
 * Loads each of Assets and hands it to Each with its index (null when it does not load), then calls Then, which answers.
 * What FirstSeconds (in Play one frame's share) do not get through goes on a little each frame, as the request's latent reply: the editor and
 * everybody else's calls go on meanwhile, and cancel_task stops it. A search through the texts of a game's 800 assets held
 * the editor for over a minute. A batch step, whose caller reads its reply at once, visits them all here. Each and Then
 * only read, and a cancel answers that nothing was changed; where Each changes assets, Changes is the object Then answers
 * with: what each turn changed is kept in it (McpKeepForLaterReply), a turn takes a second, none is taken while a game
 * plays, and a cancel answers with it. What names what is counted; other work than assets goes through as empty paths.
 * Game thread.
 */
void McpVisitAssets(UEngineWireSubsystem& Bridge, const FString& RequestId, const FString& Action,
                    TSharedPtr<FMcpBridgeWebSocket> Socket, TArray<FSoftObjectPath> Assets,
                    TFunction<void(int32, UObject*)> Each, TFunction<void(UEngineWireSubsystem&)> Then, double FirstSeconds = 1.0,
                    TSharedPtr<FJsonObject> Changes = nullptr, const TCHAR* What = TEXT("assets"));
