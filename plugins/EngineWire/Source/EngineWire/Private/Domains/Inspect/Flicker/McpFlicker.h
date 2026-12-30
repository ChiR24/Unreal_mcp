// McpFlicker.h: inspect find_flicker. One moment of the running game, or of the level viewport, is drawn again and again.
// Nothing moves meanwhile but the camera, by less than a tenth of a pixel, so what still changes from drawing to drawing is
// flicker, which no single picture shows: two surfaces in one plane, an effect drawn after the smoothing, edges finer than the
// smoothing holds.
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class FSceneView;
class UEngineWireSubsystem;
class UMaterialInterface;
class UPrimitiveComponent;
class UWorld;

namespace McpFlicker
{
/** A part of the picture that flickers. */
struct FSpot
{
    FIntRect Box;             // in pixels of the picture
    TArray<FIntPoint> Points; // of it, in the same, the middle one first, then spread over it: each the one that changes most around there
    double Percent = 0.0;     // of the picture, its flickering pixels alone
};

/** What flickers in the drawings it was shown. */
struct FMap
{
    /** One more drawing of the same moment. */
    void See(const TArray<FColor>& Pixels, const FIntPoint& Size);

    /** Of the picture. */
    double Percent() const;

    /** Largest first, at most Most. */
    TArray<FSpot> Spots(int32 Most) const;

    int32 Drawings = 0;

private:
    bool Flickers(int32 At) const { return Turns[At] >= 4; }

    FIntPoint Full = FIntPoint::ZeroValue, Small = FIntPoint::ZeroValue; // the picture, and the reduced one that is compared
    int32 Cell = 1;                                                      // pixels of the picture to one of that, each way
    TArray<float> Peak;  // the brightness it last turned from, or has reached since
    TArray<int8> Way;    // brighter 1, darker -1, not changed yet 0
    TArray<uint8> Turns; // how often it turned back
};

/** A drawn surface that a line through the picture meets. */
struct FSurface
{
    const UPrimitiveComponent* Part = nullptr;
    const UMaterialInterface* Material = nullptr;
    double Distance = 0.0;
    FVector At = FVector::ZeroVector;
    FVector Normal = FVector::ZeroVector;
    int32 Slot = 0; // of Part's materials
};

/** Every surface drawn along Line from From, nearest first: read off the triangles, since scenery often collides with nothing. It
 *  ends at the first in a level the active caller may not see. Of: that actor's meshes alone. */
TArray<FSurface> Along(UWorld& World, const FVector& From, const FVector& Line, const AActor* Of = nullptr);

/** Whether the two lie in one plane, so that the renderer cannot tell which is in front. */
bool InOnePlane(const FSurface& A, const FSurface& B);

/** Where two faces of what View shows lie in one plane, each place once, the widest first; what is found in Seconds. */
TArray<FVector> PlanesInView(UWorld& World, const FSceneView& View, double Seconds);

/** What makes View flicker as a whole, a sentence each with what helps: screen effects drawn after the smoothing, the smoothing
 *  itself. OutSmoothing names it. */
TArray<FString> Reasons(const FSceneView& View, FString& OutSmoothing);

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpFlicker
