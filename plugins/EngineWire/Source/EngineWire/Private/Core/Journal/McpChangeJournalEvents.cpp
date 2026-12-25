// Copyright (c) 2025 EngineWire Contributors
//
// The journal's package events: assets the registry hears created, removed or renamed, packages saved, levels opened;
// the journal's Start and Stop, which bind them around the object events (McpChangeJournal.cpp); and what the
// transports' threads may read of it: the session under a lock, the latest number atomically.

#include "Core/Journal/McpChangeJournal.h"

#include "Core/Journal/McpChangeJournalState.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ITransaction.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include <atomic>
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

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
FDelegateHandle GMarkedDirtyHandle;
FDelegateHandle GMapOpenedHandle, GDirtyStateHandle;
// Only a template actually observed opening dirty can start untouched. Resetting undo never renews this evidence.
TWeakObjectPtr<UPackage> PristineTemplate;
void InvalidateTemplate(UPackage* Package)
{
    if (IsInGameThread() && PristineTemplate.Get() == Package) PristineTemplate.Reset();
}
FDelegateHandle GReplacedHandle;

// The registry reports every asset it finds while it scans at startup: only what it hears after that is a change.
void OnAssetEvent(const FAssetData& Data, uint8 Event, const FString& OldPath)
{
    const FAssetRegistryModule* Module = FModuleManager::GetModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry"));
    if (!IsInGameThread() || !Module || Module->Get().IsLoadingAssets() || !IsJournalledPackage(Data.PackageName.ToString()))
    {
        return;
    }
    FJournalState& State = JournalState();
    const int32 Index = PackageEntry(Data.PackageName);
    FJournalEntry& Entry = Touch(Index, Event);
    Entry.OldPath = OldPath.IsEmpty() ? Entry.OldPath : OldPath;
    // A rename takes its asset's unsaved changes to the new package: the clients that made them stay theirs.
    const FName From = OldPath.IsEmpty() ? NAME_None : FName(*FPackageName::ObjectPathToPackageName(OldPath));
    if (const int32* Old = From.IsNone() || From == Data.PackageName ? nullptr : State.ByPackage.Find(From))
    {
        CarryClients(State.Entries[Index], State.Entries[*Old], CleanSeqOf(From));
    }
    // The registry also adds an asset when it finds its file: a Blueprint's create saves it and then scans the folder.
    // A package on disk with no unsaved edit in memory holds no change, so the call running now (the creator's) is no
    // unsaved change of it: another app's later edit read as both apps' work, and a restart as both apps' loss.
    const UPackage* Loaded = Event == JournalAdded ? FindObject<UPackage>(nullptr, *Data.PackageName.ToString()) : nullptr;
    if (Event == JournalAdded && !(Loaded && Loaded->IsDirty()) && FPackageName::DoesPackageExist(Data.PackageName.ToString()))
    {
        NoteClean(Data.PackageName);
    }
}

void OnAssetRenamed(const FAssetData& Data, const FString& OldObjectPath)
{
    OnAssetEvent(Data, JournalRenamed, OldObjectPath);
}

// An autosave writes a backup, not the asset. A World Partition actor's own package is no journal row, yet saving it
// saves that actor's changes: its mark is kept all the same.
void OnSaved(const FString& Filename, UPackage* Package, FObjectPostSaveContext Context)
{
    const bool bJournalled = Package && IsJournalledPackage(Package->GetName());
    if (!IsInGameThread() || !Package || (Context.GetSaveFlags() & SAVE_FromAutosave) || Context.IsProceduralSave() ||
        Package->HasAnyPackageFlags(PKG_PlayInEditor) || (!bJournalled && !Package->GetName().Contains(TEXT("/__External"))))
    {
        return;
    }
    if (bJournalled)
    {
        FJournalEntry& Entry = Touch(PackageEntry(Package->GetFName()), JournalSaved);
        Entry.bLevel = Entry.bLevel || Package->HasAnyPackageFlags(PKG_ContainsMap);
        JournalState().SavedFiles.AddUnique(Filename);
    }
    NoteClean(Package->GetFName());
}

// A handler that edits an asset without Modify() (the material graph edits, until they recorded an undo step) still
// marks its package dirty, and the journal heard of that nowhere: the call's reply named no changed package and so
// said nothing about undo, while the next undo took back the call before it. Inside a request of this server an asset
// package marked dirty is one the call changed. Levels and the actors' own packages are left to the rows their actors
// already get; undo and redo set dirty flags their own way, as for Modify.
void OnMarkedDirty(UPackage* Package, bool /*bWasDirty*/)
{
    InvalidateTemplate(Package);
    if (!IsInGameThread() || !Package || CurrentBy() != JournalByMcp || GIsTransacting ||
        Package->HasAnyPackageFlags(PKG_PlayInEditor | PKG_ContainsMap))
    {
        return;
    }
    const FString Name = Package->GetName();
    if (IsJournalledPackage(Name) && !Name.Contains(TEXT("/__External")))
    {
        Touch(PackageEntry(Package->GetFName()), JournalModified);
        // Which NoteHeld asks. The engine tells of an object's Modify() once a frame, and a script's steps share one, as a
        // handed step's record and the edit after it do: the first mark in a step has it tell again (this Modify() is told
        // next), or an edit that undo does take back read as one made outside any step.
        const FGuid Step = GUndo ? GUndo->GetContext().TransactionId : FGuid();
        if (JournalState().MarkedInStep != Step)
        {
            JournalState().MarkedInStep = Step;
            FCoreUObjectDelegates::ObjectsModifiedThisFrame.Empty();
        }
    }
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
void RememberTemplate(UPackage* Package)
{
    PristineTemplate = Package && Package->IsDirty() && Package->GetName().StartsWith(TEXT("/Temp/")) ? Package : nullptr;
}

void OnMapOpened(const FString& Filename, bool bAsTemplate)
{
    UWorld* World = McpHandlerUtils::GetEditorWorldUnheld();
    ForgetActorsOf(World);
    RememberTemplate(bAsTemplate && World ? World->GetOutermost() : nullptr);
    FString PackageName;
    if (!bAsTemplate && FPackageName::TryConvertFilenameToLongPackageName(Filename, PackageName) &&
        IsJournalledPackage(PackageName))
    {
        Touch(PackageEntry(FName(*PackageName)), JournalOpened).bLevel = true;
        NoteClean(FName(*PackageName));
    }
}
} // namespace

bool IsPristineTemplate(const UPackage* Package)
{
    return Package && IsInGameThread() && PristineTemplate.Get() == Package;
}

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

FString PublishedSession()
{
    FScopeLock Lock(&GPublishedLock);
    return GPublishedSession;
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

void LetRegistryReadSaves()
{
    const TArray<FString> Files = MoveTemp(JournalState().SavedFiles);
    JournalState().SavedFiles.Reset();
    IAssetRegistry* Registry = Files.Num() > 0 ? IAssetRegistry::Get() : nullptr;
    if (Registry && !Registry->IsLoadingAssets())
    {
        Registry->ScanModifiedAssetFiles(Files);
    }
}

void Start()
{
    JournalState().Session = FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8).ToLower();
    PublishSession(JournalState().Session);
    StartReaches();
    BindObjectEvents();
    BindValueEvents();
    GSavedHandle = UPackage::PackageSavedWithContextEvent.AddStatic(&OnSaved);
    GMarkedDirtyHandle = UPackage::PackageMarkedDirtyEvent.AddStatic(&OnMarkedDirty);
    GDirtyStateHandle = UPackage::PackageDirtyStateChangedEvent.AddStatic(&InvalidateTemplate);
    GMapOpenedHandle = FEditorDelegates::OnMapOpened.AddStatic(&OnMapOpened);
    GReplacedHandle = FCoreUObjectDelegates::OnObjectsReplaced.AddStatic(&OnObjectsReplaced);
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    GAssetAddedHandle = Registry.OnAssetAdded().AddLambda([](const FAssetData& Data) { OnAssetEvent(Data, JournalAdded, FString()); });
    GAssetRemovedHandle = Registry.OnAssetRemoved().AddLambda([](const FAssetData& Data) { OnAssetEvent(Data, JournalRemoved, FString()); });
    GAssetRenamedHandle = Registry.OnAssetRenamed().AddStatic(&OnAssetRenamed);
    StartRunRecord();
}

void Stop()
{
    StopRunRecord(true);
    UnbindObjectEvents();
    UnbindValueEvents();
    UPackage::PackageSavedWithContextEvent.Remove(GSavedHandle);
    UPackage::PackageMarkedDirtyEvent.Remove(GMarkedDirtyHandle);
    UPackage::PackageDirtyStateChangedEvent.Remove(GDirtyStateHandle);
    PristineTemplate.Reset();
    FEditorDelegates::OnMapOpened.Remove(GMapOpenedHandle);
    FCoreUObjectDelegates::OnObjectsReplaced.Remove(GReplacedHandle);
    if (FAssetRegistryModule* Module = FModuleManager::GetModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry")))
    {
        Module->Get().OnAssetAdded().Remove(GAssetAddedHandle);
        Module->Get().OnAssetRemoved().Remove(GAssetRemovedHandle);
        Module->Get().OnAssetRenamed().Remove(GAssetRenamedHandle);
    }
    StopReaches();
    JournalState() = FJournalState();
    PublishSession(FString());
}
} // namespace McpChangeJournal

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Testing/McpIsolatedTest.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveUntitledTemplate, "EngineWire.Preservation.UntitledTemplate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveUntitledTemplate::RunTest(const FString&)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    using namespace McpChangeJournal;
    const TGuardValue<TWeakObjectPtr<UPackage>> Guard(PristineTemplate, TWeakObjectPtr<UPackage>());
    UPackage* Template = McpCreatePackageOrNull(TEXT("/Temp/McpTemplate_") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
    if (!TestNotNull(TEXT("template package"), Template)) return false;
    Template->SetDirtyFlag(true);
    TestFalse(TEXT("unknown dirty package is not pristine"), IsPristineTemplate(Template));
    RememberTemplate(Template);
    TestTrue(TEXT("template observed at load"), IsPristineTemplate(Template));
    Template->MarkPackageDirty();
    TestFalse(TEXT("nontransactional edit invalidates it while already dirty"), IsPristineTemplate(Template));
    Template->SetDirtyFlag(false);
    Template->SetDirtyFlag(true);
    TestFalse(TEXT("changing dirtiness cannot recover template status"), IsPristineTemplate(Template));
    Template->SetDirtyFlag(false);
    Template->MarkAsGarbage();
    return true;
}
#endif
