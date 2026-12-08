// Copyright (c) 2025 EngineWire Contributors
//
// What an editor restart took from each client. The journal lives in memory, so an app whose editor was stopped and
// started again between two of its calls went on as if nothing had happened: its unsaved levels and assets were back at
// their last save (or gone, if never saved), and nothing told it. Each client's latest call and the packages it left
// unsaved are kept in Saved/MCP/unsaved-by-client.json while the editor runs; the next run reads the file and tells each
// client once, on its first reply, what the restart took.

#include "Core/Journal/McpChangeJournal.h"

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
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UObjectGlobals.h"

namespace McpChangeJournal
{
namespace RestartParts // named: a unity blob merges files, and anonymous helper names collide
{
constexpr int32 MaxPlacesKept = 20;
constexpr int32 MaxPlacesNamed = 8;
constexpr double RefreshSeconds = 10.0;

// A client as a run left it: its latest call, when that run started, and the packages it had left unsaved.
struct FClientWork
{
    FString LastCallUtc;
    FString RunStartUtc;
    TArray<FString> Unsaved;
    int32 UnsavedCount = 0;
};

struct FRunRecord
{
    FString Path;
    FString StartUtc;
    TMap<FString, FClientWork> Previous; // what earlier runs left, by client identity
    TMap<FString, FString> Seen;         // this run's clients, by identity: their latest call
    TMap<FString, FString> Pending;      // a client told of nothing yet: the request whose reply tells it
    TSet<FString> Told;
    FString Written;
    double BuiltAt = 0.0;
    bool bDirty = false;
    FTSTicker::FDelegateHandle Ticker;
};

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
    return Work;
}

TSharedRef<FJsonObject> WriteWork(const FString& Identity, const FClientWork& Work)
{
    const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("identity"), Identity);
    Row->SetStringField(TEXT("lastCallUtc"), Work.LastCallUtc);
    Row->SetStringField(TEXT("runStartUtc"), Work.RunStartUtc);
    Row->SetArrayField(TEXT("unsaved"), McpHandlerUtils::ToJsonStringArray(Work.Unsaved));
    Row->SetNumberField(TEXT("unsavedCount"), Work.UnsavedCount);
    return Row;
}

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
    Json->SetStringField(TEXT("runStartUtc"), Run.StartUtc);
    Json->SetArrayField(TEXT("clients"), Rows);
    return Json;
}

void Flush(bool bForce)
{
    FRunRecord& Run = Record();
    const double Now = FPlatformTime::Seconds();
    // A run no client called leaves the earlier run's file as it was. Packages are looked up by name: never while
    // one is being saved or the garbage collector runs.
    if (Run.Seen.Num() == 0 || (!Run.bDirty && !bForce && Now - Run.BuiltAt < RefreshSeconds) || UE::IsSavingPackage() ||
        IsGarbageCollecting())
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

void StartRunRecord(const FString& PathOverride)
{
    using namespace RestartParts;
    FRunRecord& Run = Record();
    StopRunRecord(false);
    Run = FRunRecord();
    Run.Path = PathOverride.IsEmpty() ? FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("unsaved-by-client.json")) : PathOverride;
    FString Text;
    TSharedPtr<FJsonObject> Old;
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    double Pid = 0.0;
    if (FFileHelper::LoadFileToString(Text, *Run.Path) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Old) &&
        Old.IsValid() && Old->TryGetArrayField(TEXT("clients"), Rows) && Rows)
    {
        // This process starting the journal again (the subsystem made anew) lost nothing, as its packages are still
        // loaded: the run goes on, with its own clients, and the earlier runs' clients it has not told yet.
        const bool bSameRun = Old->TryGetNumberField(TEXT("pid"), Pid) && static_cast<uint32>(Pid) == FPlatformProcess::GetCurrentProcessId() &&
            Old->TryGetStringField(TEXT("runStartUtc"), Run.StartUtc);
        for (const TSharedPtr<FJsonValue>& Value : *Rows)
        {
            const TSharedPtr<FJsonObject>* Row = nullptr;
            FString Identity;
            if (Value.IsValid() && Value->TryGetObject(Row) && Row && (*Row)->TryGetStringField(TEXT("identity"), Identity) && !Identity.IsEmpty())
            {
                const FClientWork Work = ReadWork(*Row);
                if (bSameRun && Work.RunStartUtc == Run.StartUtc)
                {
                    Run.Seen.Add(Identity, Work.LastCallUtc);
                }
                else
                {
                    Run.Previous.Add(Identity, Work);
                }
            }
        }
    }
    if (Run.StartUtc.IsEmpty())
    {
        Run.StartUtc = FDateTime::UtcNow().ToIso8601();
    }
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
