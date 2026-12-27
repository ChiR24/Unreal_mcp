// McpPlayThroughProgress.h: what control_editor play_through makes of the places a player was. He gets on as long as he
// reaches new ground; where that ends for a while is a place at which somebody who does not know the game gives up.
#pragma once

#include "CoreMinimal.h"

namespace McpPlayThrough
{
/** How the game was at one look. */
enum class ELook : uint8
{
    Running,
    Paused, // its time stood still since the last look
    NoPawn, // the player has none: a title screen, a death that waits
};

/** A place at which nothing new was reached for a while. */
struct FStop
{
    FString Level;
    FVector Where = FVector::ZeroVector; // where he stands, or the last new ground of one who does not stand
    double At = 0.0;                     // seconds into the run at which it began
    double Seconds = 0.0;                // how long it lasted, or has so far
    double Paused = 0.0, Pawnless = 0.0; // of those
    int32 PutBack = 0;                   // how often the game put him back to where he had been before
    FBox Moved = FBox(ForceInit);        // where he was, from half the wait on
    bool bWentOn = false;                // new ground came after all

    /** paused, no_pawn, put_back, standing or going_round. */
    const TCHAR* Kind() const;
};

/** Those of Now that Known has not got, digits aside, and all of them into it: a gate that goes on while the player stands says
 *  something new, where a clock on the screen only counts. */
TArray<FString> NewTexts(const TArray<FString>& Now, TSet<FString>& Known);

/** Fed with where the player is, frame by frame. */
struct FProgress
{
    double GroundCm = 200.0;    // new ground is a cube of this size he was not in yet
    double StuckSeconds = 10.0; // this long without any is a stop

    TArray<FStop> Stops;
    int32 PutBack = 0;
    int32 Ground = 0;

    /** Clock: seconds into the run. bAnother: the level was opened anew, or he is another pawn at another place (IsAnother). Speed:
     *  his own, in cm a second. True when this look makes a stop. */
    bool See(double Clock, ELook Look, const FString& Level, const FVector& Where, bool bAnother, double Speed = 0.0);

    /** Whether a pawn that is not the one he was a look ago begins somewhere else: one close by is what he mounted. */
    bool IsAnother(const FVector& Where) const { return FVector::Dist(Where, Last) > GroundCm; }

    /** Seconds since new ground was reached. */
    double Still() const { return Clock - LastNew; }

    /** Whether the last of Stops still lasts. */
    bool IsStopped() const { return bStopped; }

private:
    TMap<FString, TSet<FIntVector>> Reached;
    FStop Open; // from the last new ground on
    FVector Last = FVector::ZeroVector;
    double Clock = 0.0, LastNew = 0.0;
    bool bSeen = false, bStopped = false;
};
} // namespace McpPlayThrough
