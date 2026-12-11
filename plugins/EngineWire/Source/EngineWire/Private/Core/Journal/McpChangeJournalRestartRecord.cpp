// Copyright (c) 2025 EngineWire Contributors
//
// Reading the restart records: one file per editor process in Saved/MCP/unsaved-by-client/. A record of a process that is
// gone holds clients to tell, and one editor alone takes it; one of another editor of the project still running is that
// editor's own. A record taken is renamed <pid>.json.taken-<taker pid>-<taker instance>-<taker program> until the
// taker's own record holds its clients and names it: from then on that record alone tells them, whoever takes it.

#include "Core/Journal/McpChangeJournalRestartRecord.h"

#include "Dom/JsonValue.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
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

FClientWork ReadWork(const TSharedPtr<FJsonObject>& Row)
{
    FClientWork Work;
    Row->TryGetStringField(TEXT("lastCallUtc"), Work.LastCallUtc);
    Row->TryGetStringField(TEXT("runStartUtc"), Work.RunStartUtc);
    Row->TryGetStringArrayField(TEXT("unsaved"), Work.Unsaved);
    double Count = 0.0;
    Work.UnsavedCount = Row->TryGetNumberField(TEXT("unsavedCount"), Count) ? static_cast<int32>(Count) : Work.Unsaved.Num();
    const TArray<TSharedPtr<FJsonValue>>* Files = nullptr;
    for (const TSharedPtr<FJsonValue>& Value : Row->TryGetArrayField(TEXT("files"), Files) && Files ? *Files : TArray<TSharedPtr<FJsonValue>>())
    {
        const TSharedPtr<FJsonObject>* File = nullptr;
        FUnsavedPlace Place;
        if (Value.IsValid() && Value->TryGetObject(File) && File && (*File)->TryGetStringField(TEXT("place"), Place.Place) &&
            (*File)->TryGetStringField(TEXT("file"), Place.File))
        {
            Work.Files.Add(Place);
        }
    }
    return Work;
}

// A record as written (whole or not at all): its clients, its writer and the records it took.
TSharedPtr<FJsonObject> ReadRecord(const FString& File)
{
    FString Text;
    TSharedPtr<FJsonObject> Json;
    return FFileHelper::LoadFileToString(Text, *File) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) ? Json : nullptr;
}

TSharedRef<FJsonObject> WriteWork(const FString& Identity, const FClientWork& Work)
{
    const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("identity"), Identity);
    Row->SetStringField(TEXT("lastCallUtc"), Work.LastCallUtc);
    Row->SetStringField(TEXT("runStartUtc"), Work.RunStartUtc);
    Row->SetArrayField(TEXT("unsaved"), McpHandlerUtils::ToJsonStringArray(Work.Unsaved));
    Row->SetNumberField(TEXT("unsavedCount"), Work.UnsavedCount);
    if (Work.Files.Num() > 0)
    {
        TArray<TSharedPtr<FJsonValue>> Files;
        for (const FUnsavedPlace& Place : Work.Files)
        {
            const TSharedRef<FJsonObject> File = MakeShared<FJsonObject>();
            File->SetStringField(TEXT("place"), Place.Place);
            File->SetStringField(TEXT("file"), Place.File);
            Files.Add(MakeShared<FJsonValueObject>(File));
        }
        Row->SetArrayField(TEXT("files"), Files);
    }
    return Row;
}

// A client two gone runs both left: what both took, as of its later call.
void Merge(TMap<FString, FClientWork>& Into, const FString& Identity, const FClientWork& Work)
{
    FClientWork* Had = Into.Find(Identity);
    if (!Had)
    {
        Into.Add(Identity, Work);
        return;
    }
    const int32 Unlisted = FMath::Max(0, Had->UnsavedCount - Had->Unsaved.Num()) + FMath::Max(0, Work.UnsavedCount - Work.Unsaved.Num());
    for (const FString& Place : Work.Unsaved)
    {
        Had->Unsaved.AddUnique(Place);
    }
    Had->UnsavedCount = Had->Unsaved.Num() + Unlisted;
    Had->Unsaved.SetNum(FMath::Min(Had->Unsaved.Num(), MaxPlacesKept));
    if (Work.LastCallUtc > Had->LastCallUtc)
    {
        Had->LastCallUtc = Work.LastCallUtc;
        Had->RunStartUtc = Work.RunStartUtc;
    }
}

bool SameProgram(const FString& Running, const FString& Recorded)
{
    const FString Name = FPaths::GetBaseFilename(Running);
    return Name.IsEmpty() || Name.Equals(FPaths::GetBaseFilename(Recorded), ESearchCase::IgnoreCase);
}

FString OwnInstance()
{
    return FApp::GetInstanceId().ToString(EGuidFormats::Digits);
}

FString OwnProgram()
{
    return FPaths::GetBaseFilename(FPlatformProcess::ExecutablePath());
}

// The process that wrote a record still runs it: another process, running, and still the program that wrote it (a pid
// the system has given to another program since is no editor). A record without its program was written by this
// program.
bool OwnerLives(uint32 Pid, const FString& Program)
{
    return Pid != 0 && Pid != FPlatformProcess::GetCurrentProcessId() && FPlatformProcess::IsApplicationRunning(Pid) &&
        SameProgram(FPlatformProcess::GetApplicationName(Pid), Program.IsEmpty() ? FPlatformProcess::ExecutablePath() : Program);
}

void AddRows(FRunRecord& Run, const TArray<TSharedPtr<FJsonValue>>& Rows, const FString& SameRunStart)
{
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
    const TSharedPtr<FJsonObject> Old = ReadRecord(From);
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    double Pid = 0.0;
    FString Instance, Program, RunStart;
    if (!Old.IsValid())
    {
        IFileManager::Get().Delete(*From, false, false, true); // written whole or not at all: this one can never be read
        return;
    }
    if (!Old->TryGetArrayField(TEXT("clients"), Rows) || !Rows || !Old->TryGetNumberField(TEXT("pid"), Pid))
    {
        return;
    }
    Old->TryGetStringField(TEXT("instanceId"), Instance);
    Old->TryGetStringField(TEXT("program"), Program);
    const uint32 Own = FPlatformProcess::GetCurrentProcessId();
    if (Taken.IsEmpty())
    {
        if (OwnerLives(static_cast<uint32>(Pid), Program))
        {
            return;
        }
        // This process starting the journal again (the subsystem made anew) lost nothing, as its packages are still
        // loaded: the run goes on, with its own clients and the earlier runs' clients it has not told yet. A record at
        // this pid that another process wrote is a gone process's, and this run's own record replaces it.
        if (static_cast<uint32>(Pid) == Own && Instance == OwnInstance() && Old->TryGetStringField(TEXT("runStartUtc"), RunStart))
        {
            Run.StartUtc = RunStart;
            AddRows(Run, *Rows, RunStart);
            return;
        }
        if (static_cast<uint32>(Pid) == Own)
        {
            AddRows(Run, *Rows, FString());
            return;
        }
    }
    else if (Taker != Own && OwnerLives(Taker, TakerProgram))
    {
        return; // taken by an editor that still runs (a pid the system has given to another program since is none)
    }
    else if (Run.Held.Contains(FPaths::GetCleanFilename(Taken)))
    {
        // Its taker's record holds those clients (as it left them: one it told is no longer there), and that record
        // tells them: this run's own, or a stopped taker's that this run or another editor takes.
        IFileManager::Get().Delete(*Taken, false, false, true);
        return;
    }
    else if (Taker == Own && TakerInstance == OwnInstance())
    {
        // Taken by this run already, and not held in its own record yet: its clients are told from here, and it stays
        // until that record is written.
        Run.Taken.Add(Taken);
        AddRows(Run, *Rows, FString());
        return;
    }
    // Taken by a rename, which one editor alone wins: another editor starting now reads the record no more.
    const FString Mine = FString::Printf(TEXT("%s.taken-%u-%s-%s"), *File, Own, *OwnInstance(), *OwnProgram());
    if (!IFileManager::Get().Move(*Mine, *From, false, false, false, true))
    {
        return;
    }
    IFileManager::Get().Delete(*(File + TEXT(".tmp")), false, false, true);
    Run.Taken.Add(Mine);
    AddRows(Run, *Rows, FString());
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
