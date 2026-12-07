// Copyright (c) 2025 EngineWire Contributors
//
// The journal's package events: assets the registry hears created, removed or renamed, packages saved, levels opened;
// the journal's Start and Stop, which bind them around the object events (McpChangeJournal.cpp); and what the
// transports' threads may read of it: the session under a lock, the latest number atomically.

#include "Core/Journal/McpChangeJournal.h"

#include "Core/Journal/McpChangeJournalState.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "GameFramework/Actor.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include <atomic>

namespace McpChangeJournal
{
namespace
{
FCriticalSection GPublishedLock;
FString GPublishedSession;
std::atomic<uint64> GPublishedSeq{0};

void PublishSession(const FString& Session)
{
    FScopeLock Lock(&GPublishedLock);
    GPublishedSession = Session;
    GPublishedSeq.store(0, std::memory_order_relaxed);
}

FDelegateHandle GAssetAddedHandle;
FDelegateHandle GAssetRemovedHandle;
FDelegateHandle GAssetRenamedHandle;
FDelegateHandle GSavedHandle;
FDelegateHandle GMapOpenedHandle;
FDelegateHandle GReplacedHandle;

// The registry reports every asset it finds while it scans at startup: only what it hears after that is a change.
void OnAssetEvent(const FAssetData& Data, uint8 Event, const FString& OldPath)
{
    const FAssetRegistryModule* Module = FModuleManager::GetModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry"));
    if (!IsInGameThread() || !Module || Module->Get().IsLoadingAssets() || !IsJournalledPackage(Data.PackageName.ToString()))
    {
        return;
    }
    FJournalEntry& Entry = Touch(PackageEntry(Data.PackageName), Event);
    Entry.OldPath = OldPath.IsEmpty() ? Entry.OldPath : OldPath;
}

void OnAssetRenamed(const FAssetData& Data, const FString& OldObjectPath)
{
    OnAssetEvent(Data, JournalRenamed, OldObjectPath);
}

// An autosave writes a backup, not the asset.
void OnSaved(const FString& /*Filename*/, UPackage* Package, FObjectPostSaveContext Context)
{
    if (!IsInGameThread() || !Package || (Context.GetSaveFlags() & SAVE_FromAutosave) || Context.IsProceduralSave() ||
        Package->HasAnyPackageFlags(PKG_PlayInEditor) || !IsJournalledPackage(Package->GetName()))
    {
        return;
    }
    FJournalEntry& Entry = Touch(PackageEntry(Package->GetFName()), JournalSaved);
    Entry.bLevel = Entry.bLevel || Package->HasAnyPackageFlags(PKG_ContainsMap);
    NoteClean(Entry);
}

// A compile replaces each placed instance of the Blueprint with a new actor at the same path, and the row follows it: a
// drone whose Blueprint compiled six times read as seven rows, six of them for actors that no longer existed.
void OnObjectsReplaced(const TMap<UObject*, UObject*>& Replaced)
{
    FJournalState& State = JournalState();
    if (!IsInGameThread() || State.Entries.Num() == 0)
    {
        return;
    }
    for (const TPair<UObject*, UObject*>& Pair : Replaced)
    {
        const int32* Known = Pair.Key ? State.ByObject.Find(FObjectKey(Pair.Key)) : nullptr;
        AActor* Actor = Cast<AActor>(Pair.Value);
        if (!Known || *Known == INDEX_NONE || !Actor || !State.Entries[*Known].bActor || State.ByObject.Contains(FObjectKey(Actor)))
        {
            continue;
        }
        const int32 Index = *Known;
        State.ByObject.Remove(FObjectKey(Pair.Key));
        State.ByObject.Add(FObjectKey(Actor), Index);
        State.Entries[Index].Actor = Actor;
    }
}

// Opening a level loads, fixes up and labels its actors, inside the request that opened it or none: no change of theirs
// is one yet. The event comes last in the editor's LoadMap, after every fix-up.
void OnMapOpened(const FString& Filename, bool bAsTemplate)
{
    ForgetActorsOf(GEditor ? GEditor->GetEditorWorldContext().World() : nullptr);
    FString PackageName;
    if (!bAsTemplate && FPackageName::TryConvertFilenameToLongPackageName(Filename, PackageName) &&
        IsJournalledPackage(PackageName))
    {
        FJournalEntry& Entry = Touch(PackageEntry(FName(*PackageName)), JournalOpened);
        Entry.bLevel = true;
        NoteClean(Entry);
    }
}
} // namespace

bool InRequest()
{
    return !JournalState().RequestId.IsEmpty();
}

FString CurrentRequest()
{
    const FJournalState& State = JournalState();
    return State.RequestDepth > 0 ? State.RequestId : FString();
}

void PublishSeq(uint64 Seq)
{
    GPublishedSeq.store(Seq, std::memory_order_relaxed);
}

uint64 LatestSeq()
{
    return GPublishedSeq.load(std::memory_order_relaxed);
}

FString LatestCursor(uint64* OutSeq)
{
    FScopeLock Lock(&GPublishedLock);
    const uint64 Seq = LatestSeq();
    if (OutSeq)
    {
        *OutSeq = Seq;
    }
    return GPublishedSession.IsEmpty() ? FString() : GPublishedSession + TEXT(".") + LexToString(Seq);
}

void Start()
{
    JournalState().Session = FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8).ToLower();
    PublishSession(JournalState().Session);
    BindObjectEvents();
    BindValueEvents();
    GSavedHandle = UPackage::PackageSavedWithContextEvent.AddStatic(&OnSaved);
    GMapOpenedHandle = FEditorDelegates::OnMapOpened.AddStatic(&OnMapOpened);
    GReplacedHandle = FCoreUObjectDelegates::OnObjectsReplaced.AddStatic(&OnObjectsReplaced);
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    GAssetAddedHandle = Registry.OnAssetAdded().AddLambda([](const FAssetData& Data) { OnAssetEvent(Data, JournalAdded, FString()); });
    GAssetRemovedHandle = Registry.OnAssetRemoved().AddLambda([](const FAssetData& Data) { OnAssetEvent(Data, JournalRemoved, FString()); });
    GAssetRenamedHandle = Registry.OnAssetRenamed().AddStatic(&OnAssetRenamed);
}

void Stop()
{
    UnbindObjectEvents();
    UnbindValueEvents();
    UPackage::PackageSavedWithContextEvent.Remove(GSavedHandle);
    FEditorDelegates::OnMapOpened.Remove(GMapOpenedHandle);
    FCoreUObjectDelegates::OnObjectsReplaced.Remove(GReplacedHandle);
    if (FAssetRegistryModule* Module = FModuleManager::GetModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry")))
    {
        Module->Get().OnAssetAdded().Remove(GAssetAddedHandle);
        Module->Get().OnAssetRemoved().Remove(GAssetRemovedHandle);
        Module->Get().OnAssetRenamed().Remove(GAssetRenamedHandle);
    }
    JournalState() = FJournalState();
    PublishSession(FString());
}
} // namespace McpChangeJournal
