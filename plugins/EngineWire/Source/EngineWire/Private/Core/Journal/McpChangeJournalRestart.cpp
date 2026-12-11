// Copyright (c) 2025 EngineWire Contributors
//
// What an editor restart took from each client. The journal lives in memory, so an app whose editor was stopped and
// started again between two of its calls went on as if nothing had happened: its unsaved levels and assets were back at
// their last save (or gone, if never saved), and nothing told it. Each editor process keeps its clients' latest calls and
// the packages each left unsaved in Saved/MCP/unsaved-by-client/<pid>.json while it runs. The next run takes the records
// of processes that are gone (never one of another editor of the project still running, and one editor alone takes each),
// tells each of their clients once, on its first successful reply that reaches it, what the restart took, and carries
// the clients it has not told yet in its own record, as the earlier run left them.

#include "Core/Journal/McpChangeJournal.h"

#include "Core/Journal/McpChangeJournalRestartRecord.h"
#include "Core/Journal/McpChangeJournalState.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Subsystem/McpEndpointFile.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/DateTime.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace McpChangeJournal
{
namespace RestartParts // named: a unity blob merges files, and anonymous helper names collide
{
// Whether a place this run's client left unsaved before the journal started again still is: its file not saved or
// opened since, and loaded and unsaved.
bool StillUnsaved(const FUnsavedPlace& Kept)
{
    const UPackage* Loaded = JournalState().CleanByPackage.Contains(FName(*Kept.File)) ? nullptr : FindObject<UPackage>(nullptr, *Kept.File);
    return Loaded && Loaded->IsDirty();
}

// This run's clients with what they leave unsaved now, each place with its file; and each earlier run's client not told
// yet (not heard from since, its replies failed, or the reply that told it not known yet to have reached it) as that run
// left it, in a row of its own: this process starting the journal again reads that row as one to tell still, and this
// run's as its own.
TSharedRef<FJsonObject> Build()
{
    FRunRecord& Run = Record();
    const TMap<FString, TArray<FUnsavedPlace>> Unsaved = UnsavedByClient();
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const TPair<FString, FString>& Client : Run.Seen)
    {
        FClientWork Work;
        Work.LastCallUtc = Client.Value;
        Work.RunStartUtc = Run.StartUtc;
        Work.Files = Unsaved.FindRef(Client.Key);
        if (TArray<FUnsavedPlace>* Kept = Run.Kept.Find(Client.Key))
        {
            Kept->RemoveAll([](const FUnsavedPlace& Place) { return !StillUnsaved(Place); });
            for (const FUnsavedPlace& Place : *Kept)
            {
                Work.Files.AddUnique(Place);
            }
        }
        for (const FUnsavedPlace& Place : Work.Files)
        {
            Work.Unsaved.AddUnique(Place.Place);
        }
        Work.UnsavedCount = Work.Unsaved.Num();
        Work.Unsaved.SetNum(FMath::Min(Work.Unsaved.Num(), MaxPlacesKept));
        Rows.Add(MakeShared<FJsonValueObject>(WriteWork(Client.Key, Work)));
    }
    for (const TPair<FString, FClientWork>& Client : Run.Previous)
    {
        if (!Run.Told.Contains(Client.Key) || Run.Unconfirmed.Contains(Client.Key))
        {
            Rows.Add(MakeShared<FJsonValueObject>(WriteWork(Client.Key, Client.Value)));
        }
    }
    TArray<FString> Taken;
    for (const FString& File : Run.Taken)
    {
        Taken.Add(FPaths::GetCleanFilename(File));
    }
    const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
    Json->SetNumberField(TEXT("pid"), static_cast<double>(FPlatformProcess::GetCurrentProcessId()));
    Json->SetStringField(TEXT("instanceId"), OwnInstance());
    Json->SetStringField(TEXT("program"), OwnProgram());
    Json->SetStringField(TEXT("processStart"), OwnStart());
    Json->SetStringField(TEXT("runStartUtc"), Run.StartUtc);
    Json->SetArrayField(TEXT("clients"), Rows);
    Json->SetArrayField(TEXT("taken"), McpHandlerUtils::ToJsonStringArray(Taken));
    return Json;
}

void Flush(bool bForce)
{
    FRunRecord& Run = Record();
    const double Now = FPlatformTime::Seconds();
    // A run with no client of its own or carried writes nothing. Packages are looked up by name: never while one is
    // being saved or the garbage collector runs.
    if ((Run.Seen.Num() == 0 && Run.Previous.Num() == 0) || (!Run.bDirty && !bForce && Now - Run.BuiltAt < RefreshSeconds) ||
        UE::IsSavingPackage() || IsGarbageCollecting())
    {
        return;
    }
    // A record at this run's own name that could not be read (nor set aside) is read first: never written over unread.
    if (!Run.Unread.IsEmpty())
    {
        const FString Unread = MoveTemp(Run.Unread);
        Load(Run, Unread, FString(), 0, FString(), FString());
        if (!Run.Unread.IsEmpty()) { return; }
    }
    Run.bDirty = false;
    Run.BuiltAt = Now;
    const TSharedRef<FJsonObject> Json = Build();
    FString Text;
    FJsonSerializer::Serialize(Json, TJsonWriterFactory<>::Create(&Text));
    if (Text != Run.Written && McpEndpointFile::WriteWhole(Run.Path, Json))
    {
        Run.Written = MoveTemp(Text);
    }
    // The taken records' clients are in this record now, which names them. One that would not go stays listed, for the
    // next write.
    if (!Run.Written.IsEmpty())
    {
        Run.Taken.RemoveAll([](const FString& File) { return IFileManager::Get().Delete(*File, false, false, true); });
    }
}

// The client RequestId's reply tells of the restart (game thread: the record is its state), unless a script awaits it or
// another reply of the client told it already.
const FString* NoticeDue(const FString& RequestId)
{
    const FString* Identity = IsInGameThread() && !RequestId.IsEmpty() ? Record().Pending.Find(RequestId) : nullptr;
    return Identity && !Record().Told.Contains(*Identity) && !FMcpResponseCaptureRegistry::Get().IsCapturing(RequestId) ? Identity : nullptr;
}

// The reply that told Client reached it: its other calls tell nothing, and the record no longer holds what it lost. One
// that did not leaves it to tell.
void NoteReached(const FString& Client, bool bReached)
{
    FRunRecord& Run = Record();
    Run.Unconfirmed.Remove(Client);
    Run.bDirty = true;
    if (bReached)
    {
        for (TMap<FString, FString>::TIterator Call = Run.Pending.CreateIterator(); Call; ++Call)
        {
            if (Call.Value() == Client)
            {
                Call.RemoveCurrent();
            }
        }
    }
    else
    {
        Run.Told.Remove(Client);
    }
}

FString Places(const FClientWork& Work)
{
    TArray<FString> Named;
    for (const FString& Place : Work.Unsaved)
    {
        if (Named.Num() < MaxPlacesNamed)
        {
            Named.Add(Place + (FPackageName::DoesPackageExist(Place) ? TEXT(" (back to its last save)") : TEXT(" (never saved: gone)")));
        }
    }
    const int32 More = FMath::Max(Work.UnsavedCount, Work.Unsaved.Num()) - Named.Num();
    return FString::Join(Named, TEXT(", ")) + (More > 0 ? FString::Printf(TEXT(", and %d more"), More) : FString());
}

void Watch()
{
    Record().Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float) { Flush(false); return true; }), 2.0f);
}

FRunRecord SetAside()
{
    StopRunRecord(true);
    FRunRecord Kept = MoveTemp(Record());
    Record() = FRunRecord();
    return Kept;
}

void PutBack(FRunRecord&& Run)
{
    StopRunRecord(false);
    Record() = MoveTemp(Run);
    if (!Record().Path.IsEmpty())
    {
        Watch();
    }
}
} // namespace RestartParts

void StartRunRecord(const FString& Folder)
{
    using namespace RestartParts;
    FRunRecord& Run = Record();
    StopRunRecord(false);
    Run = FRunRecord();
    const FString Dir = Folder.IsEmpty() ? FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("unsaved-by-client")) : Folder;
    Run.Path = FPaths::Combine(Dir, FString::Printf(TEXT("%u.json"), FPlatformProcess::GetCurrentProcessId()));
    LoadFolder(Run, Dir);
    if (Run.StartUtc.IsEmpty())
    {
        Run.StartUtc = FDateTime::UtcNow().ToIso8601();
    }
    // The clients taken from gone processes go into this run's own record at once, and their records go.
    Flush(true);
    Watch();
}

void StopRunRecord(bool bWrite)
{
    RestartParts::FRunRecord& Run = RestartParts::Record();
    if (Run.Ticker.IsValid())
    {
        FTSTicker::GetCoreTicker().RemoveTicker(Run.Ticker);
        Run.Ticker.Reset();
        if (bWrite)
        {
            RestartParts::Flush(true);
        }
    }
}

void MarkRunRecordDirty()
{
    RestartParts::Record().bDirty = true;
}

void NoteRequestClient(const FString& RequestId)
{
    FMcpCapabilityPrincipal Found;
    const FMcpCapabilityPrincipal* Caller = McpPrequeueGate::FindRequestPrincipal(RequestId, Found) ? &Found : McpCapabilityPrincipal::ActiveRequestPrincipal();
    RestartParts::FRunRecord& Run = RestartParts::Record();
    if (!Caller || Caller->Identity.IsEmpty() || Run.Path.IsEmpty())
    {
        return;
    }
    Run.Seen.Add(Caller->Identity, FDateTime::UtcNow().ToIso8601());
    Run.bDirty = true;
    if (Run.Previous.Contains(Caller->Identity) && !Run.Told.Contains(Caller->Identity))
    {
        Run.Pending.Add(RequestId, Caller->Identity); // each call of the client may be the one whose reply tells it
    }
}

void AddRestartNotice(const FString& RequestId, const TSharedPtr<FJsonObject>& Result)
{
    RestartParts::FRunRecord& Run = RestartParts::Record();
    const FString* Identity = RestartParts::NoticeDue(RequestId);
    if (!Identity || !Result.IsValid())
    {
        return;
    }
    const FString Client = *Identity;
    const RestartParts::FClientWork& Work = Run.Previous.FindChecked(Client);
    const UWorld* Open = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    const FString Level = Open ? Open->GetOutermost()->GetName() : FString(TEXT("none"));
    McpHandlerUtils::AppendWarning(Result, RestartParts::NoticeOpening + FString::Printf(
        TEXT(" (at %s; this run started at %s). %s The open level is now %s: read again what you rely on from before."),
        *Work.LastCallUtc, *Run.StartUtc,
        Work.Unsaved.Num() > 0 ? *FString::Printf(TEXT("What you had left unsaved then is lost: %s."), *RestartParts::Places(Work))
                                : TEXT("You had left nothing unsaved then."),
        Level.StartsWith(TEXT("/Temp/")) ? TEXT("an untitled level") : *Level));
    Run.Told.Add(Client);
    Run.Unconfirmed.Add(Client);
    Run.Telling.Add(RequestId, Client);
    Run.bDirty = true;
}

TSharedPtr<FJsonObject> WithRestartNotice(const FString& RequestId, const TSharedPtr<FJsonObject>& Result)
{
    if (!RestartParts::NoticeDue(RequestId))
    {
        return Result;
    }
    const TSharedPtr<FJsonObject> Told = MakeShared<FJsonObject>();
    if (Result.IsValid())
    {
        Told->Values = Result->Values;
    }
    AddRestartNotice(RequestId, Told);
    return Told;
}

TFunction<void(bool)> RestartNoticeOutcome(const FString& RequestId)
{
    if (!IsInGameThread())
    {
        return nullptr;
    }
    RestartParts::FRunRecord& Run = RestartParts::Record();
    Run.Pending.Remove(RequestId); // answered
    FString Client;
    if (!Run.Telling.RemoveAndCopyValue(RequestId, Client))
    {
        return nullptr;
    }
    return [Client](bool bReached) { RestartParts::NoteReached(Client, bReached); };
}
} // namespace McpChangeJournal
