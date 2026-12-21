// Copyright (c) 2025 EngineWire Contributors
//
// What a request itself touched (TouchedBy), for the reply funnel's write contracts. Touch (McpChangeJournal.cpp)
// records it under the request's id in every bracket the request opens, apart from the bounded entries, so a request
// that touches more rows than the journal keeps still counts each; its reply forgets it (ForgetTouches).

#include "Core/Journal/McpChangeJournal.h"

#include "Core/Journal/McpChangeJournalState.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"

namespace McpChangeJournal
{
void TouchedBy(const FString& RequestId, TArray<FRequestTouch>& OutTouches)
{
    const FJournalState& State = JournalState();
    const TMap<FString, FRequestRow>* Rows = RequestId.IsEmpty() ? nullptr : State.RequestEvents.Find(RequestId);
    if (!Rows)
    {
        return;
    }
    for (const TPair<FString, FRequestRow>& Pair : *Rows)
    {
        const uint8 Events = Pair.Value.Events;
        FRequestTouch& Touch = OutTouches.AddDefaulted_GetRef();
        Touch.Path = Pair.Key;
        Touch.Actor = Pair.Value.Actor;
        Touch.bActor = Pair.Value.bActor;
        Touch.bAdded = (Events & JournalAdded) != 0;
        Touch.bModified = (Events & JournalModified) != 0;
        Touch.bDeleted = (Events & (JournalDeleted | JournalRemoved)) != 0;
        Touch.bSaved = (Events & JournalSaved) != 0;
        Touch.bRenamed = (Events & JournalRenamed) != 0;
    }
}

// A package the running request made and renamed away before its reply is no change of the request's: nothing was
// there before it and nothing is there after. An engine factory makes its asset where the factory decides (a rig
// beside its mesh) and the handler renames it to where it was asked for; the receipt then listed the factory's place
// as changed, which read as a write into the mesh's own folder. A rename records no removal on the package it leaves,
// so the journal is asked for a row this request renamed from it. Read from the journal's own rows: the request's
// touch records are gone by the time its reply lists what it changed (ForgetTouches). A package the request also
// removed may have been there before it (a row keeps only the last of each event), and one that holds an asset again (a
// redirector, a new asset) is there after it: both stay changes.
bool MadeAndGone(const FJournalEntry& Made)
{
    const FJournalState& State = JournalState();
    if (Made.AddedSeq <= State.WarnUntil || Made.RemovedSeq > State.WarnUntil)
    {
        return false;
    }
    const bool bRenamedAway = State.Entries.ContainsByPredicate([&State, &Made](const FJournalEntry& Entry) {
        return Entry.LastSeq > State.WarnUntil && (Entry.Events & JournalRenamed) != 0 && Entry.Path != Made.Path &&
               FPackageName::ObjectPathToPackageName(Entry.OldPath) == Made.Path;
    });
    const FAssetRegistryModule* Module = FModuleManager::GetModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry"));
    TArray<FAssetData> Now;
    return bRenamedAway && !(Module && Module->Get().GetAssetsByPackageName(FName(*Made.Path), Now) && Now.Num() > 0);
}

void ForgetTouches(const FString& RequestId)
{
    JournalState().RequestEvents.Remove(RequestId);
}
} // namespace McpChangeJournal
