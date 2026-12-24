// Copyright (c) 2025 EngineWire Contributors
//
// What a request itself touched (TouchedBy), for the reply funnel's write contracts. Touch (McpChangeJournal.cpp)
// records it under the request's id in every bracket the request opens, apart from the bounded entries, so a request
// that touches more rows than the journal keeps still counts each; its reply forgets it (ForgetTouches). And what of it
// no undo takes back (ChangedOutsideUndo), for the reply's undo block and a failed script's notUndone.

#include "Core/Journal/McpChangeJournal.h"

#include "Core/Journal/McpChangeJournalState.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"
#include "Misc/ITransaction.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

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

// An asset's change is told by its package, which a Modify() marks dirty before anyone hears of the object (OnMarkedDirty). The
// object tells whether undo takes the change back: Modify() saves it into the open undo step only when it is transactional,
// which a class default object is not. A step handed over records what its edit may change before anything does, and marks
// nothing by that (McpOwnTransaction.h): until something is marked in a step, its Modify() calls tell of no change. Taken
// for one, a read of an asset with unsaved edits answered that it had changed it. A compile modifies what it rebuilds.
bool NoteHeld(const UObject* Object)
{
    const UActorComponent* Component = Cast<UActorComponent>(Object);
    const AActor* Actor = Component ? Component->GetOwner() : Cast<AActor>(Object);
    if (!Object || (Actor && !Actor->IsTemplate()))
    {
        return false;
    }
    FJournalState& State = JournalState();
    const int32* Row = State.ByPackage.Find(Object->GetOutermost()->GetFName());
    if (Row && !GIsReinstancing && !GCompilingBlueprint && State.MarkedInStep == (GUndo ? GUndo->GetContext().TransactionId : FGuid()))
    {
        FJournalEntry& Entry = State.Entries[*Row];
        (GUndo && Object->HasAnyFlags(RF_Transactional) ? Entry.HeldSeq : Entry.UnheldSeq) = State.Seq;
    }
    return true;
}

void NotePutBack(const UObject& Object)
{
    FJournalState& State = JournalState();
    if (const int32* Row = State.ByPackage.Find(Object.GetOutermost()->GetFName()))
    {
        State.Entries[*Row].HeldSeq = State.Seq;
        State.Entries[*Row].UnheldSeq = 0;
    }
}

// A step that held every change and kept none found nothing changed in the end: a refused edit, or a value set to what it
// was. A failed script named the assets of its refused step as ones its rollback had not reached.
TArray<FString> ChangedOutsideUndo(uint64 After)
{
    TArray<FString> Paths;
    for (const FJournalEntry& Entry : JournalState().Entries)
    {
        const bool bHeld = Entry.HeldSeq > After && FMath::Max3(Entry.UnheldSeq, Entry.AddedSeq, Entry.RemovedSeq) <= After;
        if (!Entry.bActor && !Entry.bLevel && Entry.LastSeq > After && !bHeld && !MadeAndGone(Entry))
        {
            Paths.Add(Entry.Path);
        }
    }
    return Paths;
}

void ForgetTouches(const FString& RequestId)
{
    JournalState().RequestEvents.Remove(RequestId);
}
} // namespace McpChangeJournal
