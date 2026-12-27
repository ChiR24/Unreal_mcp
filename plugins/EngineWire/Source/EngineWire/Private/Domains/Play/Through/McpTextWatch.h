// McpTextWatch.h: the texts that come up in a running game, and those gone again before a player could have read them. Whoever makes a
// game knows what its popups say and does not see it: in one, 113 of 142 were gone too soon.
#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectKey.h"

class FJsonObject;
class UWorld;

namespace McpTextWatch
{
/** A text the running game shows. */
struct FSaid
{
    FObjectKey Source; // the part that shows it
    FString Text;
    FString By; // that part's name
    bool bInSight = true;
};

/** One gone too soon, told once however often it came up. */
struct FGone
{
    FString Text, By;
    double At = 0.0;                   // seconds into the watch at which it came up first
    double Seconds = 0.0, Total = 0.0; // it stood: the shortest time, and all of them together
    int32 Times = 0;
    bool bRead = false; // it stood long enough once
};

/** The seconds in which somebody who also plays notices Text and reads it: 0.9 and one for every 17 letters, about as subtitles are
 *  timed. 0 for one that holds no word, such as +100. */
double Needs(const FString& Text);

struct FWatch
{
    /** Looks at the game that runs in World, five times a second at most. */
    void Look(UWorld& World);

    /** What the game shows at Clock, in seconds as the player lives through them. */
    void See(double Clock, const TArray<FSaid>& Now);

    /** The level goes, and its texts with it: none of them was meant to be that short. */
    void Forget() { Shown.Reset(); }

    /** Those gone too soon, the one that lacked most first. */
    TArray<FGone> TooShort() const;

    /** Into an answer's Data: textsCameUp, textsTooShort. What there is to say of them, or nothing. */
    FString Tell(FJsonObject& Data) const;

private:
    struct FShown
    {
        FString Text, By;
        double Since = 0.0;
        bool bCameUp = false; // in sight, once the watch had begun
    };
    TArray<FSaid> InGame(UWorld& World) const;
    void Judge(const FShown& Was, double Clock);

    TMap<FObjectKey, FShown> Shown;
    TMap<FString, FGone> Gone; // by their words
    TWeakObjectPtr<UWorld> Last;
    double Lived = 0.0, WorldClock = 0.0, NextLook = 0.0;
    int32 CameUp = 0;
    bool bBegan = false;
};
} // namespace McpTextWatch
