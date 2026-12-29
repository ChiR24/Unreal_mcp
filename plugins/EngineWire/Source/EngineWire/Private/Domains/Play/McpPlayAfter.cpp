// Copyright (c) 2025 EngineWire Contributors
//
// options.afterPlay: a call that waits in the queue while Play runs and goes first once it has ended. Several sessions that
// share one editor test their game by turns, and every edit sent meanwhile was refused: the caller polled for the end of a
// Play and lost the few seconds before the next one began.

#include "Domains/Play/McpPlaySession.h"

#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"

#include <atomic>

namespace McpPlaySession
{
namespace PlayAfterParts // named: a unity blob merges files, and anonymous helper names collide
{
FCriticalSection GMutex; // the transport's thread adds a call, the game thread serves it
// ponytail: a waiting call that is cancelled leaves its id here until the editor closes; nothing asks for it again.
TSet<FString> GWaiting;
// Somebody who tests their game ends it and starts it again within seconds. What waited began in between, and held their next
// Play up or landed in it; so it waits this long after a Play that no call started. One a call started ends for it at once.
constexpr double TheirBreak = 15.0;
std::atomic<double> GTheirsSeen{-TheirBreak}; // when such a Play last ran, as the queue saw it
} // namespace PlayAfterParts

bool PlayHolds()
{
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        if (!RunsForCall()) PlayAfterParts::GTheirsSeen = FPlatformTime::Seconds();
        return true;
    }
    return TheirsJustEnded();
}

bool TheirsJustEnded()
{
    return FPlatformTime::Seconds() < PlayAfterParts::GTheirsSeen + PlayAfterParts::TheirBreak;
}

void RunAfterPlay(const FString& RequestId, const bool bWait)
{
    FScopeLock Lock(&PlayAfterParts::GMutex);
    if (bWait)
    {
        PlayAfterParts::GWaiting.Add(RequestId);
    }
    else
    {
        PlayAfterParts::GWaiting.Remove(RequestId);
    }
}

bool RunsAfterPlay(const FString& RequestId)
{
    FScopeLock Lock(&PlayAfterParts::GMutex);
    return PlayAfterParts::GWaiting.Contains(RequestId);
}

TArray<int32> ServableNow(const TArray<FQueuedCall>& Calls, const bool bPlaying, const bool bScriptRuns)
{
    TArray<int32> Served[2]; // the others, and those that wait for the end of Play
    bool bScript[2] = {bScriptRuns, bScriptRuns};
    {
        FScopeLock Lock(&PlayAfterParts::GMutex);
        for (int32 Index = 0; Index < Calls.Num(); ++Index)
        {
            const int32 Which = PlayAfterParts::GWaiting.Contains(Calls[Index].RequestId) ? 1 : 0;
            // What waits keeps its order behind a script: an edit sent after one built on what the script makes, and ran
            // between two of its steps.
            if (!bScript[Which] || !(Which == 1 || Calls[Index].bScript || Calls[Index].bStartsPlay))
            {
                Served[Which].Add(Index);
                bScript[Which] |= Calls[Index].bScript;
            }
        }
    }
    return bPlaying || Served[1].Num() == 0 ? Served[0] : Served[1];
}
} // namespace McpPlaySession
