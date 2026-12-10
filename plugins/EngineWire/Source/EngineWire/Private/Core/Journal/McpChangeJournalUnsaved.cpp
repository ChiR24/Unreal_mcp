// Copyright (c) 2025 EngineWire Contributors
//
// Who made a package's unsaved changes: the journal's rows for it (an asset's or a level's own, and those of the actors
// a level holds) since it was last saved or opened, and whether it is the open level. An app sharing the editor with
// another saw a level it had never opened listed as unsaved and could not tell whose change it was, or whether saving or
// dropping it would touch another app's work.

#include "Core/Journal/McpChangeJournal.h"

#include "Core/Journal/McpChangeJournalState.h"

#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

namespace McpChangeJournal
{
namespace
{
// What the journal kept of one package's changes since it was last saved or opened.
struct FUnsavedChanges
{
    TArray<FString> Clients;
    FString LastClient;
    FString LastAction;
    uint64 LastSeq = 0;
    bool bUser = false;
};

void Merge(FUnsavedChanges& Into, const FJournalEntry& Entry, uint64 CleanSeq)
{
    for (const FJournalClient& Client : Entry.Clients)
    {
        if (Client.LastSeq <= CleanSeq)
        {
            continue;
        }
        Into.Clients.AddUnique(Client.Identity);
        if (Client.LastSeq > Into.LastSeq)
        {
            Into.LastSeq = Client.LastSeq;
            Into.LastClient = Client.Identity;
            Into.LastAction = Client.LastAction;
        }
    }
    Into.bUser = Into.bUser || Entry.LastUserSeq > CleanSeq;
}

// The package an actor's row changes, whose save cleans it: its level's, or a World Partition actor's own. A deleted
// actor's is the one it had (a World Partition actor's path names the level, not the package its deletion dirtied).
FName ActorPackage(const FJournalEntry& Entry)
{
    if (const AActor* Actor = Entry.Actor.Get())
    {
        return Actor->GetPackage()->GetFName();
    }
    return Entry.Package.IsNone() ? FName(*FPackageName::ObjectPathToPackageName(Entry.Path)) : Entry.Package;
}

// The level package an actor's row belongs to: a World Partition actor's own package is not its level's (and on recent
// engines GetOutermost answers the actor's own package too, so the level's is asked of the level).
FName LevelPackageOf(const FJournalEntry& Entry)
{
    const AActor* Actor = Entry.Actor.Get();
    const ULevel* Level = Actor ? Actor->GetLevel() : nullptr;
    return Level ? Level->GetPackage()->GetFName() : FName(*FPackageName::ObjectPathToPackageName(Entry.Path));
}

// kind (level, actor for a level's external actor or object package, asset), inOpenLevel and an actor package's level.
void AddPlace(const TSharedPtr<FJsonObject>& Row, UPackage* Package, const UWorld* Open, const TMap<const UPackage*, const ULevel*>& Parts)
{
    if (const UWorld* World = UWorld::FindWorldInPackage(Package))
    {
        Row->SetStringField(TEXT("kind"), TEXT("level"));
        Row->SetBoolField(TEXT("inOpenLevel"), World == Open || (Open && World->PersistentLevel && Open->GetLevels().Contains(World->PersistentLevel)));
        return;
    }
    const ULevel* const* Level = Parts.Find(Package);
    if (Level || Package->GetName().Contains(TEXT("/__External")))
    {
        Row->SetStringField(TEXT("kind"), TEXT("actor"));
        Row->SetBoolField(TEXT("inOpenLevel"), Level != nullptr);
        if (Level)
        {
            Row->SetStringField(TEXT("level"), (*Level)->GetOutermost()->GetName());
        }
        return;
    }
    Row->SetStringField(TEXT("kind"), TEXT("asset"));
}
} // namespace

TMap<FString, TArray<FUnsavedPlace>> UnsavedByClient()
{
    const FJournalState& State = JournalState();
    TMap<FString, TArray<FUnsavedPlace>> Out;
    TSet<FString> Listed; // client, place and file: a level's thousand actors in one file are one row
    const auto Add = [&Out, &Listed](const FJournalEntry& Entry, FName Package, uint64 CleanSeq, const FString& Place)
    {
        const FString File = Package.ToString();
        const UPackage* Loaded = FindObject<UPackage>(nullptr, *File);
        if (!Loaded || !Loaded->IsDirty())
        {
            return;
        }
        for (const FJournalClient& Client : Entry.Clients)
        {
            bool bListed = true;
            if (Client.LastSeq > CleanSeq)
            {
                Listed.Add(Client.Identity + TEXT("\n") + Place + TEXT("\n") + File, &bListed);
            }
            if (!bListed)
            {
                Out.FindOrAdd(Client.Identity).Add({Place, File});
            }
        }
    };
    for (const TPair<FName, int32>& Kept : State.ByPackage)
    {
        Add(State.Entries[Kept.Value], Kept.Key, CleanSeqOf(Kept.Key), Kept.Key.ToString());
    }
    // An actor's change is lost with the file it is in (its level's, or a World Partition actor's own), and named by its level.
    for (const FJournalEntry& Entry : State.Entries)
    {
        if (Entry.bActor)
        {
            const FName Own = ActorPackage(Entry);
            Add(Entry, Own, CleanSeqOf(Own), LevelPackageOf(Entry).ToString());
        }
    }
    return Out;
}

TArray<TSharedPtr<FJsonValue>> UnsavedBy(const TArray<UPackage*>& Packages, int32 Max)
{
    const FJournalState& State = JournalState();
    TMap<FName, FUnsavedChanges> Changes;
    for (int32 Index = 0; Index < Packages.Num() && Index < Max; ++Index)
    {
        Changes.Add(Packages[Index]->GetFName());
    }
    // An asset's or a level's own row, then each actor row under the package it changes, each judged against that
    // package's latest save.
    for (const TPair<FName, int32>& Kept : State.ByPackage)
    {
        FUnsavedChanges* Into = Changes.Find(Kept.Key);
        const FJournalEntry& Entry = State.Entries[Kept.Value];
        if (Into && CallerMaySee(Entry))
        {
            Merge(*Into, Entry, CleanSeqOf(Kept.Key));
        }
    }
    for (const FJournalEntry& Entry : State.Entries)
    {
        if (!Entry.bActor || !CallerMaySee(Entry))
        {
            continue;
        }
        // A World Partition actor whose own file is not listed goes under its level, unless that file was saved since:
        // an untitled level's actor files are not listed apart, and the level's loss takes them with it.
        const FName Own = ActorPackage(Entry);
        const FName Level = LevelPackageOf(Entry);
        if (FUnsavedChanges* Into = Changes.Find(Own))
        {
            Merge(*Into, Entry, CleanSeqOf(Own));
        }
        else if (FUnsavedChanges* InLevel = Changes.Find(Level))
        {
            Merge(*InLevel, Entry, FMath::Max(CleanSeqOf(Own), CleanSeqOf(Level)));
        }
    }
    const UWorld* Open = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    TMap<const UPackage*, const ULevel*> Parts;
    for (const ULevel* Level : Open ? Open->GetLevels() : TArray<ULevel*>())
    {
        for (UPackage* External : Level ? Level->GetLoadedExternalObjectPackages() : TArray<UPackage*>())
        {
            Parts.Add(External, Level);
        }
    }
    const FMcpCapabilityPrincipal* Caller = McpCapabilityPrincipal::ActiveRequestPrincipal();
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 Index = 0; Index < Packages.Num() && Index < Max; ++Index)
    {
        const FUnsavedChanges& Kept = Changes.FindChecked(Packages[Index]->GetFName());
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("package"), Packages[Index]->GetName());
        AddPlace(Row, Packages[Index], Open, Parts);
        Row->SetBoolField(TEXT("journalled"), Kept.Clients.Num() > 0 || Kept.bUser);
        Row->SetArrayField(TEXT("clients"), McpHandlerUtils::ToJsonStringArray(Kept.Clients));
        if (Caller)
        {
            Row->SetBoolField(TEXT("byYou"), Kept.Clients.Contains(Caller->Identity));
        }
        Row->SetBoolField(TEXT("byUser"), Kept.bUser);
        if (!Kept.LastClient.IsEmpty())
        {
            Row->SetStringField(TEXT("lastClient"), Kept.LastClient);
            Row->SetStringField(TEXT("lastAction"), Kept.LastAction);
        }
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Rows;
}
} // namespace McpChangeJournal
