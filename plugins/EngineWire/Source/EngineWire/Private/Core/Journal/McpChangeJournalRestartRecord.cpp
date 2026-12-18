// Copyright (c) 2025 EngineWire Contributors
//
// Reading the restart records: one file per editor process in Saved/MCP/unsaved-by-client/. A record of a process that is
// gone holds clients to tell, and one editor alone takes it; one of another editor of the project still running is that
// editor's own. A record taken is renamed <pid>.json.taken-<taker pid>-<taker instance>-<taker program> until the
// taker's own record holds its clients and names it: from then on that record alone tells them, whoever takes it.

#include "Core/Journal/McpChangeJournalRestartRecord.h"

#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace McpChangeJournal
{
namespace RestartParts
{
FRunRecord& Record()
{
    static FRunRecord Run;
    return Run;
}

// A record as written (whole or not at all): its clients, its writer and the records it took. bRead: whether the file could
// be read at all (one held by another program for a moment is read again later).
TSharedPtr<FJsonObject> ReadRecord(const FString& File, bool* bRead = nullptr)
{
    FString Text;
    TSharedPtr<FJsonObject> Json;
    const bool bLoaded = FFileHelper::LoadFileToString(Text, *File);
    if (bRead)
    {
        *bRead = bLoaded;
    }
    return bLoaded && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) ? Json : nullptr;
}

// The record of the editor that took a record (its pid and instance, from the taken record's name): under its own name, or
// under that name taken in turn by another editor. A name listed that cannot be read by then may have been taken meanwhile
// (a rename; by the time it is looked for, the record can be under that name again), so the folder is listed again; a
// record changes names only as an editor takes it, a few times at most. One still there that cannot be read in the last
// listing (another program holds it for a moment) may be it: bUnsure tells so when none is found.
TSharedPtr<FJsonObject> TakerRecord(const FString& Dir, uint32 Taker, const FString& Instance, bool* bUnsure)
{
    const FString Own = FString::Printf(TEXT("%u.json"), Taker);
    bool bRenamed = true;
    bool bUnread = false;
    for (int32 Listing = 0; bRenamed && Listing < MaxTakerListings; ++Listing)
    {
        bRenamed = false;
        bUnread = false;
        TArray<FString> Names;
        IFileManager::Get().FindFiles(Names, *FPaths::Combine(Dir, Own + TEXT("*")), true, false);
        for (const FString& Name : Names)
        {
            FString Written;
            bool bRead = true;
            const FString File = FPaths::Combine(Dir, Name);
            const TSharedPtr<FJsonObject> Found = Name == Own || Name.StartsWith(Own + TEXT(".taken-")) ? ReadRecord(File, &bRead) : nullptr;
            if (Found.IsValid() && Found->TryGetStringField(TEXT("instanceId"), Written) && Written == Instance)
            {
                return Found;
            }
            bRenamed |= !bRead;
            bUnread |= !bRead && FPaths::FileExists(File);
        }
    }
    if (bUnsure)
    {
        *bUnsure = bUnread;
    }
    return nullptr;
}

// Whether a taken record is held: named by a record as the folder was first read, or by its taker's own record now. Asked
// once that taker is gone, when its record can no longer change; a record that names one holds its clients for good. Not
// known while a record that may be the taker's cannot be read.
enum class EHeld : uint8 { No, Yes, Unknown };
EHeld IsHeld(const FRunRecord& Run, const FString& Taken, uint32 Taker, const FString& TakerInstance)
{
    const FString Name = FPaths::GetCleanFilename(Taken);
    if (Run.Held.Contains(Name))
    {
        return EHeld::Yes;
    }
    TArray<FString> Names;
    bool bUnsure = false;
    const TSharedPtr<FJsonObject> Holder = TakerRecord(FPaths::GetPath(Taken), Taker, TakerInstance, &bUnsure);
    if (Holder.IsValid())
    {
        return Holder->TryGetStringArrayField(TEXT("taken"), Names) && Names.Contains(Name) ? EHeld::Yes : EHeld::No;
    }
    return bUnsure ? EHeld::Unknown : EHeld::No;
}

// A record's clients, into this run's record, and with them the taken records it holds that are still there (one that could
// not be read or removed): this run's record names those in turn until they go, so no later editor takes them again.
void AddRows(FRunRecord& Run, const FJsonObject& Old, const TArray<TSharedPtr<FJsonValue>>& Rows, const FString& Dir,
    const FString& SameRunStart)
{
    TArray<FString> Holds;
    Old.TryGetStringArrayField(TEXT("taken"), Holds);
    for (const FString& Name : Holds)
    {
        const FString Path = FPaths::Combine(Dir, Name);
        if (FPaths::FileExists(Path))
        {
            Run.Taken.AddUnique(Path);
        }
    }
    for (const TSharedPtr<FJsonValue>& Value : Rows)
    {
        const TSharedPtr<FJsonObject>* Row = nullptr;
        FString Identity;
        if (Value.IsValid() && Value->TryGetObject(Row) && Row && (*Row)->TryGetStringField(TEXT("identity"), Identity) && !Identity.IsEmpty())
        {
            FClientWork Work = ReadWork(*Row);
            // This run's own client, with what it left unsaved (its packages are still loaded); an earlier run's, to tell.
            if (!SameRunStart.IsEmpty() && Work.RunStartUtc == SameRunStart)
            {
                Run.Seen.Add(Identity, Work.LastCallUtc);
                Run.Kept.FindOrAdd(Identity).Append(Work.Files);
            }
            else
            {
                Work.Files.Reset();
                Merge(Run.Previous, Identity, Work);
            }
        }
    }
}

// One record: this process's own (the run goes on), one a gone process left (taken, so that one editor alone tells its
// clients), or a live editor's (left alone). File is the record's own name; Taken, where a record already taken lies,
// with the editor that took it.
void Load(FRunRecord& Run, const FString& File, const FString& Taken, uint32 Taker, const FString& TakerInstance, const FString& TakerProgram)
{
    const FString& From = Taken.IsEmpty() ? File : Taken;
    const FString Dir = FPaths::GetPath(File);
    bool bRead = false;
    const TSharedPtr<FJsonObject> Old = ReadRecord(From, &bRead);
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    double Pid = 0.0;
    FString Instance, Program, RunStart;
    const uint32 Own = FPlatformProcess::GetCurrentProcessId();
    const FString Mine = FString::Printf(TEXT("%s.taken-%u-%s-%s"), *File, Own, *OwnInstance(), *OwnProgram());
    if (!Old.IsValid())
    {
        if (bRead)
        {
            IFileManager::Get().Delete(*From, false, false, true); // read, yet written whole or not at all: never a record
        }
        // One that could not be read stays, for a later run. At this run's own name, which its record is written to, it is
        // set aside as a record this run took but does not hold (read again as one), or else read again before that write.
        else if (Taken.IsEmpty() && FPaths::GetCleanFilename(File) == FString::Printf(TEXT("%u.json"), Own) &&
            !IFileManager::Get().Move(*Mine, *File, false, false, false, true))
        {
            Run.Unread = File;
        }
        return;
    }
    if (!Old->TryGetArrayField(TEXT("clients"), Rows) || !Rows || !Old->TryGetNumberField(TEXT("pid"), Pid))
    {
        return;
    }
    Old->TryGetStringField(TEXT("instanceId"), Instance);
    Old->TryGetStringField(TEXT("program"), Program);
    // This run's own record: this process starting the journal again, or a record of it set aside unread.
    const bool bOwnRun = static_cast<uint32>(Pid) == Own && Instance == OwnInstance() && Old->TryGetStringField(TEXT("runStartUtc"), RunStart);
    if (Taken.IsEmpty())
    {
        if (OwnerLives(static_cast<uint32>(Pid), Program, StartOf(Old)))
        {
            return;
        }
        // This process starting the journal again (the subsystem made anew) lost nothing, as its packages are still
        // loaded: the run goes on, with its own clients and the earlier runs' clients it has not told yet. A record at
        // this pid that another process wrote is a gone process's, and this run's own record replaces it.
        if (bOwnRun)
        {
            Run.StartUtc = RunStart;
            AddRows(Run, *Old, *Rows, Dir, RunStart);
            return;
        }
        if (static_cast<uint32>(Pid) == Own)
        {
            AddRows(Run, *Old, *Rows, Dir, FString());
            return;
        }
    }
    else if (Taker != Own && OwnerLives(Taker, TakerProgram, StartOf(TakerRecord(Dir, Taker, TakerInstance))))
    {
        return; // taken by an editor that still runs (a pid the system has given to another process since is none)
    }
    else if (const EHeld Holder = IsHeld(Run, Taken, Taker, TakerInstance); Holder != EHeld::No)
    {
        // Its taker's record holds those clients (as it left them: one it told is no longer there), and that record
        // tells them: this run's own, or a stopped taker's that this run or another editor takes. While a record that may
        // be its taker's cannot be read, it stays as it is, for a later run.
        if (Holder == EHeld::Yes)
        {
            IFileManager::Get().Delete(*Taken, false, false, true);
        }
        return;
    }
    else if (Taker == Own && TakerInstance == OwnInstance())
    {
        // Taken by this run already (or set aside unread at its own name), and not held in its own record yet: its clients
        // are told from here, and it stays until that record is written.
        Run.Taken.Add(Taken);
        Run.StartUtc = bOwnRun ? RunStart : Run.StartUtc;
        AddRows(Run, *Old, *Rows, Dir, bOwnRun ? RunStart : FString());
        return;
    }
    // Taken by a rename, which one editor alone wins: another editor starting now reads the record no more.
    if (!IFileManager::Get().Move(*Mine, *From, false, false, false, true))
    {
        return;
    }
    IFileManager::Get().Delete(*(File + TEXT(".tmp")), false, false, true);
    Run.Taken.Add(Mine);
    AddRows(Run, *Old, *Rows, Dir, FString());
}

void LoadFolder(FRunRecord& Run, const FString& Dir)
{
    // The records first, then the records already taken, as they were before this run took any: one an editor took that
    // stopped before its own record held those clients. Each record, taken or not, names the records its writer took
    // and holds: read before any is taken, as a record that names one can come after it.
    TArray<FString> Taken;
    IFileManager::Get().FindFiles(Taken, *FPaths::Combine(Dir, TEXT("*.json.taken-*")), true, false);
    Taken.Sort();
    TArray<FString> Files;
    IFileManager::Get().FindFiles(Files, *FPaths::Combine(Dir, TEXT("*.json")), true, false);
    Files.Sort();
    TArray<FString> All = Files;
    All.Append(Taken);
    for (const FString& Name : All)
    {
        TArray<FString> Held;
        const TSharedPtr<FJsonObject> Holder = ReadRecord(FPaths::Combine(Dir, Name));
        if (Holder.IsValid() && Holder->TryGetStringArrayField(TEXT("taken"), Held))
        {
            Run.Held.Append(Held);
        }
    }
    for (const FString& File : Files)
    {
        Load(Run, FPaths::Combine(Dir, File), FString(), 0, FString(), FString());
    }
    for (const FString& Name : Taken)
    {
        // <pid>.json.taken-<taker pid>-<taker instance>[-<taker program>]: an instance has no '-', a program may.
        FString Record, By, Pid, Rest, Instance, Program;
        if (Name.Split(TEXT(".taken-"), &Record, &By) && By.Split(TEXT("-"), &Pid, &Rest) && Pid.IsNumeric())
        {
            if (!Rest.Split(TEXT("-"), &Instance, &Program))
            {
                Instance = Rest;
            }
            Load(Run, FPaths::Combine(Dir, Record), FPaths::Combine(Dir, Name), static_cast<uint32>(FCString::Atoi64(*Pid)), Instance, Program);
        }
    }
    Run.Held.Reset();
}

} // namespace RestartParts
} // namespace McpChangeJournal
