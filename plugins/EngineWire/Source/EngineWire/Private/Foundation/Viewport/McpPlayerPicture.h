#pragma once

#include "CoreMinimal.h"

class FEditorViewportClient;
class UWorld;

// What a picture takes in, as the projection it is drawn with: its own angle across and up, aspect ratio bars and a
// split screen's share included. A cone of half the field of view called an actor well below a wide picture in view.

/** The picture World's first local player sees; false when none looks (Simulate) or the window has no size yet. */
bool McpPlayerPicture(const UWorld *World, FMatrix &OutViewProjection);

/** The picture of an editor viewport in perspective. */
FMatrix McpViewportPicture(FEditorViewportClient &Client);

/** The edge of the picture all of Box lies past: left, right, top, bottom or behind (the camera). Null while any of the
 *  box may be inside. */
const TCHAR *McpPastPictureEdge(const FBox &Box, const FMatrix &ViewProjection);

/** The actor of a visible particle effect of World that the picture takes in; empty when there is none. */
FString McpEffectInPicture(const UWorld *World, const FMatrix &ViewProjection);
