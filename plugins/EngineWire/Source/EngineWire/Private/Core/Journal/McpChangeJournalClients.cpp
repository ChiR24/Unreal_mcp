// Copyright (c) 2025 EngineWire Contributors
//
// Which client changed what: each call through this server runs for a principal (the project's token, a scoped token's
// profile, a remote app's sign-in, a loopback caller), and its identity is kept on what the call changed, with the call
// that changed it last. Two apps sharing one editor could not tell whose unsaved change a package held: both read "mcp".
// A request's bracket notes its client as it opens, for the record an editor restart leaves (McpChangeJournalRestart.cpp).

#include "Core/Journal/McpChangeJournal.h"
#include "Core/Journal/McpChangeJournalState.h"

#include "Dom/JsonObject.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpChangeJournal
{
namespace
{
constexpr int32 MaxJournalActions = 4;
constexpr int32 MaxJournalClients = 8;

// Identity's place among the entry's clients. A full list gives up the client whose latest change is oldest: a ninth
// app's change went unrecorded, and its own unsaved work read as another's.
FJournalClient& ClientOf(FJournalEntry& Entry, const FString& Identity)
{
    if (FJournalClient* Kept = Entry.Clients.FindByPredicate([&Identity](const FJournalClient& Each) { return Each.Identity == Identity; }))
    {
        return *Kept;
    }
    if (Entry.Clients.Num() >= MaxJournalClients)
    {
        int32 Oldest = 0;
        for (int32 At = 1; At < Entry.Clients.Num(); ++At)
        {
            Oldest = Entry.Clients[At].LastSeq < Entry.Clients[Oldest].LastSeq ? At : Oldest;
        }
        Entry.Clients.RemoveAt(Oldest);
    }
    FJournalClient& Made = Entry.Clients.AddDefaulted_GetRef();
    Made.Identity = Identity;
    return Made;
}
} // namespace

void NoteCaller(FJournalEntry& Entry, const FString& Action)
{
    if (Entry.Actions.Num() < MaxJournalActions)
    {
        Entry.Actions.AddUnique(Action);
    }
    const FMcpCapabilityPrincipal* Caller = McpCapabilityPrincipal::ActiveRequestPrincipal();
    if (!Caller || Caller->Identity.IsEmpty())
    {
        return;
    }
    FJournalClient& Client = ClientOf(Entry, Caller->Identity);
    Client.LastSeq = Entry.LastSeq;
    MarkRunRecordDirty();
    // OnObjectModified fires thousands of times in one compile: the action is copied only when it changes.
    if (!Client.LastAction.Equals(Action, ESearchCase::CaseSensitive))
    {
        Client.LastAction = Action;
    }
}

// Kept by package name, beside the entries: a full journal drops its older half, and a level's mark went with its entry,
// so changes saved long ago read as unsaved again. A World Partition actor's own package is marked too.
void NoteClean(FName Package)
{
    FJournalState& State = JournalState();
    State.CleanByPackage.Add(Package, State.Seq);
    MarkRunRecordDirty();
}

uint64 CleanSeqOf(FName Package)
{
    return JournalState().CleanByPackage.FindRef(Package);
}

void CarryClients(FJournalEntry& Into, const FJournalEntry& From, uint64 After)
{
    for (const FJournalClient& Client : From.Clients)
    {
        FJournalClient* Kept = Client.LastSeq > After ? &ClientOf(Into, Client.Identity) : nullptr;
        if (Kept && Client.LastSeq > Kept->LastSeq)
        {
            Kept->LastSeq = Client.LastSeq;
            Kept->LastAction = Client.LastAction;
        }
    }
    Into.LastUserSeq = From.LastUserSeq > After ? FMath::Max(Into.LastUserSeq, From.LastUserSeq) : Into.LastUserSeq;
}

void AddClientFields(const TSharedPtr<FJsonObject>& Row, const FJournalEntry& Entry, uint64 After)
{
    // Read with a cursor, a row is listed for what changed after it: an app that moved an actor an hour ago is not the
    // one that moved it since it last looked.
    TArray<FString> Identities;
    for (const FJournalClient& Client : Entry.Clients)
    {
        if (Client.LastSeq > After)
        {
            Identities.Add(Client.Identity);
        }
    }
    if (Identities.Num() == 0)
    {
        return;
    }
    Row->SetArrayField(TEXT("clients"), McpHandlerUtils::ToJsonStringArray(Identities));
    if (const FMcpCapabilityPrincipal* Caller = McpCapabilityPrincipal::ActiveRequestPrincipal())
    {
        Row->SetBoolField(TEXT("byYou"), Identities.Contains(Caller->Identity));
    }
}

void BeginRequest(const FString& RequestId, const FString& Action)
{
    FJournalState& State = JournalState();
    if (State.RequestDepth++ == 0)
    {
        State.RequestId = RequestId;
        State.Action = Action;
        State.WarnUntil = State.Seq;
        NoteRequestClient(RequestId);
        State.RequestEvents.Reset();
    }
}

void EndRequest()
{
    FJournalState& State = JournalState();
    if (State.RequestDepth > 0 && --State.RequestDepth == 0)
    {
        State.RequestId.Reset();
        State.Action.Reset();
    }
}
} // namespace McpChangeJournal
