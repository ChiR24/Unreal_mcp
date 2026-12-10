// Copyright (c) 2025 EngineWire Contributors
//
// What an editor restart took from each client. The journal lives in memory, so an app whose editor was stopped and
// started again between two of its calls went on as if nothing had happened: its unsaved levels and assets were back at
// their last save (or gone, if never saved), and nothing told it. Each editor process keeps its clients' latest calls and
// the packages each left unsaved in Saved/MCP/unsaved-by-client/<pid>.json while it runs. The next run takes the records
// of processes that are gone (never one of another editor of the project still running, and one editor alone takes each),
// tells each of their clients once, on its first reply, what the restart took, and carries the clients it has not told
// yet in its own record.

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
#include "Misc/App.h"
#include "Misc/DateTime.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UObjectGlobals.h"

namespace McpChangeJournal
{
namespace RestartParts // named: a unity blob merges files, and anonymous helper names collide
{
// This run's clients with what they leave unsaved now, and every earlier client not heard from since. A client that
// called again but was not told yet (its replies failed) keeps what the earlier restart took beside this run's work.
TSharedRef<FJsonObject> Build()
{
    FRunRecord& Run = Record();
    const TMap<FString, TArray<FString>> Unsaved = UnsavedByClient();
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const TPair<FString, FString>& Client : Run.Seen)
    {
        FClientWork Work;
        Work.LastCallUtc = Client.Value;
        Work.RunStartUtc = Run.StartUtc;
        const FClientWork* Earlier = Run.Told.Contains(Client.Key) ? nullptr : Run.Previous.Find(Client.Key);
        if (Earlier)
        {
            Work.Unsaved = Earlier->Unsaved;
        }
        if (const TArray<FString>* Now = Unsaved.Find(Client.Key))
        {
            for (const FString& Place : *Now)
            {
                Work.Unsaved.AddUnique(Place);
            }
        }
        Work.UnsavedCount = Work.Unsaved.Num() + (Earlier ? FMath::Max(0, Earlier->UnsavedCount - Earlier->Unsaved.Num()) : 0);
        Work.Unsaved.SetNum(FMath::Min(Work.Unsaved.Num(), MaxPlacesKept));
        Rows.Add(MakeShared<FJsonValueObject>(WriteWork(Client.Key, Work)));
    }
    for (const TPair<FString, FClientWork>& Client : Run.Previous)
    {
        if (!Run.Seen.Contains(Client.Key))
        {
            Rows.Add(MakeShared<FJsonValueObject>(WriteWork(Client.Key, Client.Value)));
        }
    }
    const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
    Json->SetNumberField(TEXT("pid"), static_cast<double>(FPlatformProcess::GetCurrentProcessId()));
    Json->SetStringField(TEXT("instanceId"), FApp::GetInstanceId().ToString(EGuidFormats::Digits));
    Json->SetStringField(TEXT("program"), FPaths::GetBaseFilename(FPlatformProcess::ExecutablePath()));
    Json->SetStringField(TEXT("runStartUtc"), Run.StartUtc);
    Json->SetArrayField(TEXT("clients"), Rows);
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
    Run.bDirty = false;
    Run.BuiltAt = Now;
    const TSharedRef<FJsonObject> Json = Build();
    FString Text;
    FJsonSerializer::Serialize(Json, TJsonWriterFactory<>::Create(&Text));
    if (Text != Run.Written && McpEndpointFile::WriteWhole(Run.Path, Json))
    {
        Run.Written = MoveTemp(Text);
    }
    // The gone processes' clients are in this record now. A record that would not go stays listed, for the next write.
    if (!Run.Written.IsEmpty())
    {
        Run.Taken.RemoveAll([](const FString& File) { return IFileManager::Get().Delete(*File, false, false, true); });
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
    Run.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float) { Flush(false); return true; }), 2.0f);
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
        Run.Pending.Add(Caller->Identity, RequestId);
    }
}

void AddRestartNotice(const FString& RequestId, const TSharedPtr<FJsonObject>& Result)
{
    RestartParts::FRunRecord& Run = RestartParts::Record();
    const FString* Identity = Run.Pending.FindKey(RequestId);
    if (!Identity || !Result.IsValid() || RequestId.IsEmpty() || FMcpResponseCaptureRegistry::Get().IsCapturing(RequestId))
    {
        return;
    }
    const FString Client = *Identity;
    const RestartParts::FClientWork& Work = Run.Previous.FindChecked(Client);
    const UWorld* Open = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    const FString Level = Open ? Open->GetOutermost()->GetName() : FString(TEXT("none"));
    McpHandlerUtils::AppendWarning(Result, FString::Printf(
        TEXT("The editor restarted since your previous call through this server (at %s; this run started at %s). %s "
             "The open level is now %s: read again what you rely on from before."),
        *Work.LastCallUtc, *Run.StartUtc,
        Work.Unsaved.Num() > 0 ? *FString::Printf(TEXT("What you had left unsaved then is lost: %s."), *RestartParts::Places(Work))
                                : TEXT("You had left nothing unsaved then."),
        Level.StartsWith(TEXT("/Temp/")) ? TEXT("an untitled level") : *Level));
    Run.Told.Add(Client);
    Run.Pending.Remove(Client);
    Run.bDirty = true;
}
} // namespace McpChangeJournal
