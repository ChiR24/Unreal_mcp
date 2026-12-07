// Copyright (c) 2025 EngineWire Contributors
//
// Which client changed what: each call through this server runs for a principal (the project's token, a scoped token's
// profile, a remote app's sign-in, a loopback caller), and its identity is kept on what the call changed, with the call
// that changed it last. Two apps sharing one editor could not tell whose unsaved change a package held: both read "mcp".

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
    FJournalClient* Client = Entry.Clients.FindByPredicate([Caller](const FJournalClient& Kept) { return Kept.Identity == Caller->Identity; });
    if (!Client && Entry.Clients.Num() < MaxJournalClients)
    {
        Client = &Entry.Clients.AddDefaulted_GetRef();
        Client->Identity = Caller->Identity;
    }
    if (Client)
    {
        Client->LastSeq = Entry.LastSeq;
        // OnObjectModified fires thousands of times in one compile: the action is copied only when it changes.
        if (!Client->LastAction.Equals(Action, ESearchCase::CaseSensitive))
        {
            Client->LastAction = Action;
        }
    }
}

void NoteClean(FJournalEntry& Entry)
{
    Entry.CleanSeq = Entry.LastSeq;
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
} // namespace McpChangeJournal
