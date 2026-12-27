// McpPlayThroughRun.h: one play_through run (McpPlayThrough.h): its keys, what it saw, and the answer made of it.
#pragma once

#include "Domains/Play/Through/McpPlayThroughProgress.h"
#include "Domains/Play/Through/McpTextWatch.h"
#include "Dom/JsonObject.h"
#include "Domains/Log/McpLogHistory.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "GameFramework/Pawn.h"

namespace McpPlayThrough
{
struct FKeyInUse
{
    FString Key;
    double Every = 0.0; // 0: held all the time
    double Hold = 0.0;
    double NextAt = 0.0;
    double DownAt = -1.0;
    uint64 DownFrame = 0;
    TWeakObjectPtr<UWorld> World; // that took the press
    bool bReached = false;        // the game took one
};

struct FRun
{
    TArray<FKeyInUse> Keys;
    FProgress Progress;
    McpTextWatch::FWatch Texts;
    double Seconds = 120.0, GiveUp = 40.0;
    double Clock = 0.0, LastGame = 0.0, LastReal = 0.0, StartReal = 0.0, NextPath = 0.0, SaidAt = 0.0;
    double LogSince = FMcpLogHistory::Now();
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<APawn> Pawn;
    FVector Where = FVector::ZeroVector;
    FString Level;
    TArray<TSharedPtr<FJsonValue>> Path, Levels;
    TArray<TSharedRef<FJsonObject>> Seen; // what was found at each of Progress.Stops
    TSet<FString> Known;                  // the texts of the last of them so far
    double LookedAt = 0.0, NewAt = 0.0;   // when it was looked at last, and when it last had something new
    TArray<FString> Pictures;
    FString PictureName, NoPicture; // why there is none, "" as long as they are taken
    FMcpEditorRunHold Hold;
    bool bCancelled = false;
    TWeakObjectPtr<UGameInstance> Session; // map travel may keep the session, restarting Play does not
    TOptional<FMcpCapabilityPrincipal> Caller;
};

/** The keys of hold and tap; why they cannot be had, or nothing. */
FString TakeKeys(const TSharedPtr<FJsonObject>& Payload, TArray<FKeyInUse>& Out);

/** One frame: the keys due, and a look at the player. Why the run is over, or nothing. */
FString Step(FRun& Run);

/** Lets go of every key still down in the game that took it. */
void LetGo(FRun& Run);

/** What there is to see at the stop just made: what the player stands against, the texts on the screen, a picture. */
void LookAround(FRun& Run);

/** A stop that lasts: the texts that have come up since. */
void LookAgain(FRun& Run);

/** What an answer says of Stop, into Row. */
void TellStop(const FStop& Stop, FJsonObject& Row);

/** The answer's data and message once the run ended for the reason Ended. */
TSharedPtr<FJsonObject> Tell(FRun& Run, const FString& Ended, FString& OutMessage, TArray<FString>& OutWarnings);
} // namespace McpPlayThrough
