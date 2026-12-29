#pragma once

#include "CoreMinimal.h"

class APlayerController;
class FEditorViewportClient;
class UWorld;

// What a picture takes in, as the projection it is drawn with: its own angle across and up, aspect ratio bars and a
// split screen's share included. A cone of half the field of view called an actor well below a wide picture in view.

/** The picture World's first local player sees; false when none looks (Simulate) or the window has no size yet. */
bool McpPlayerPicture(const UWorld *World, FMatrix &OutViewProjection);

/** The angle Player sees across a picture of Size, in degrees. The camera's own is the one across its own aspect ratio:
 *  unless the project keeps the width's (AspectRatioAxisConstraint), a wider picture shows more to the sides. */
float McpPlayerAngleAcross(const APlayerController &Player, FIntPoint Size);

/** The picture of an editor viewport in perspective. */
FMatrix McpViewportPicture(FEditorViewportClient &Client);

/** The edge of the picture all of Box lies past: left, right, top, bottom or behind (the camera). Null while any of the
 *  box may be inside. */
const TCHAR *McpPastPictureEdge(const FBox &Box, const FMatrix &ViewProjection);

/** The actor of a visible Cascade effect the picture takes in, which stands still in an editor level whose viewport is not
 *  realtime; empty when there is none, and of a running game. */
FString McpEffectInPicture(const UWorld *World, const FMatrix &ViewProjection);

/** Runs each Niagara effect the picture takes in on by three seconds, unless it has run that long or World is a running
 *  game's: for a viewport that is not realtime, where nothing ticks and a placed fire shows no flame. Begins none past
 *  half a second. */
void McpRunEffectsInPicture(const UWorld *World, const FMatrix &ViewProjection);

/** Puts the effects run on for a picture back to their start, once it is taken: the level looks as it did before, and a
 *  saved look (inspect look) still compares with it. */
void McpResetEffectsRun();
