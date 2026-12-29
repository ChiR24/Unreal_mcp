// McpInflightLedger.h — the calls this editor is running, kept in Saved/MCP/inflight.json so that when the editor dies
// the stdio proxy can say which call it was running (src/proxy/endpoint.ts reads the file by this editor's pid).
//
// An entry is written before its handler runs (phase dispatch), turns latent when the handler returns without having
// replied (the call answers later: a playtest, a sample run), and leaves the file when its reply is sent. Entries hold
// the call's tool and action and whose call it was (McpCapabilityPrincipal::CallOwner), never its parameters.
#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"

struct FMcpCapabilityPrincipal;

class FMcpInflightLedger
{
public:
    /** The editor's own ledger, in Saved/MCP. */
    static FMcpInflightLedger& Get();

    /** A ledger whose files go to Dir (tests use their own). */
    explicit FMcpInflightLedger(const FString& InDir) : Dir(InDir) {}

    /** Before a request's handler runs; on disk before it returns. Capability is "tool.action", Owner whose call it is. */
    void Dispatch(const FString& RequestId, const FString& Capability, const FString& Owner);

    /** After the handler returned: a call still listed has not replied, so it waits for a later reply. */
    void Wait(const FString& RequestId);

    /** The call answered (any outcome): it leaves the file. */
    void Done(const FString& RequestId);

    /** Whether the call is listed: dispatched and not answered yet. */
    bool IsOpen(const FString& RequestId);

    /** The waiting call dispatched last (its handler returned, its reply is still to come) and how long ago it was
     *  sent; false when none waits. Its work goes on outside any handler (a test run, an import), so it is what a
     *  caller refused by a stalled editor is told about when no handler is running. Safe off the game thread. */
    bool NewestWaiting(FString& OutCapability, double& OutSeconds);
    /** Whether a call waits for its reply that is neither RequestId nor the script RequestId is a step of: somebody's work goes
     *  on in the level that is open. */
    bool AnotherWaits(const FString& RequestId);
    /** Seconds since a call was last dispatched (since the process started, before the first). */
    double SecondsSinceCall();

    /**
     * At startup, before the first call: entries another editor process left in inflight.json (it ended while running
     * them) move into last-crash.json with that process's id and, when the crash reporter wrote one, its report; then
     * inflight.json starts empty. Returns how many moved.
     */
    int32 Start();

    /** At a clean shutdown: no entries, so nothing reads as running. */
    void Stop();

    /**
     * Inside a request's error capture, as Caller (none: an in-process call): when the last editor of this project ended
     * while running this capability, a warning says so, and how it ended, on this call's reply, once per caller (its
     * CallOwner) per editor run; the call still runs. A caller held to paths is told only of its own call that was
     * running: how another caller's call ended the editor is a record of the whole editor, as crash reports are. A
     * caller held to none is told whoever's call it was. Telling one caller uses up no other's notice.
     */
    void WarnIfEndedIn(const FString& Capability, const FMcpCapabilityPrincipal* Caller);

private:
    struct FEntry
    {
        FString RequestId;
        FString Capability;
        FString StartedAtUtc;
        bool bLatent = false;
        FString Owner;
    };

    struct FEnded
    {
        TSet<FString> Owners; // whose calls they were ("" on a row an older editor wrote)
        TSet<FString> Told;   // the callers told of it so far (CallOwner, "" for an in-process call)
    };

    void WriteLocked() const;

    const FString Dir;
    FCriticalSection Mutex;
    double LastCall = 0.0;
    TArray<FEntry> Entries; // oldest first: the call dispatched last is the one the game thread was in
    TMap<FString, FEnded> EndedIn; // what the last editor was running when it ended (Start), by capability
    FString EndedHow;              // its crash report's type and message, or that it left none
};
