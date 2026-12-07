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

// The change that last saved the package, or opened it as a level (0: neither since the editor started).
uint64 CleanSeqOf(const FJournalState& State, FName Package)
{
    const int32* Index = State.ByPackage.Find(Package);
    return Index ? State.Entries[*Index].CleanSeq : 0;
}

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

// The package an actor's row changes and the level whose save cleans it: a live actor's own package (its level's, or a
// World Partition actor's external one) and its level's; a deleted actor's, the level its path names.
void ActorPackages(const FJournalEntry& Entry, FName& OutPackage, FName& OutLevel)
{
    if (const AActor* Actor = Entry.Actor.Get())
    {
        OutPackage = Actor->GetPackage()->GetFName();
        const ULevel* Level = Actor->GetLevel();
        OutLevel = Level ? Level->GetOutermost()->GetFName() : OutPackage;
        return;
    }
    OutPackage = FName(*FPackageName::ObjectPathToPackageName(Entry.Path));
    OutLevel = OutPackage;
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

TArray<TSharedPtr<FJsonValue>> UnsavedBy(const TArray<UPackage*>& Packages, int32 Max)
{
    const FJournalState& State = JournalState();
    TMap<FName, FUnsavedChanges> Changes;
    for (int32 Index = 0; Index < Packages.Num() && Index < Max; ++Index)
    {
        Changes.Add(Packages[Index]->GetFName());
    }
    // An asset's or a level's own row, then each actor row under the package it changes, judged against its level's save.
    for (const TPair<FName, int32>& Kept : State.ByPackage)
    {
        FUnsavedChanges* Into = Changes.Find(Kept.Key);
        const FJournalEntry& Entry = State.Entries[Kept.Value];
        if (Into && CallerMaySee(Entry))
        {
            Merge(*Into, Entry, Entry.CleanSeq);
        }
    }
    for (const FJournalEntry& Entry : State.Entries)
    {
        FName Package;
        FName Level;
        if (Entry.bActor && CallerMaySee(Entry))
        {
            ActorPackages(Entry, Package, Level);
            if (FUnsavedChanges* Into = Changes.Find(Package))
            {
                Merge(*Into, Entry, CleanSeqOf(State, Level));
            }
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
