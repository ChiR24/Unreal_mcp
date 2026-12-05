#include "Domains/Sequence/RecordReplay/McpSeqTakeRecorderInternal.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Reflection/McpEnumName.h"

#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "MovieScene.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"

namespace McpSequenceRecordReplay
{
#if MCP_SEQUENCE_HAS_TAKE_RECORDER_API
namespace
{
constexpr double TakeRecorderStartGraceSeconds = 10.0;

bool HasSourceConfigurationRequest(
    const TSharedPtr<FJsonObject>& Payload)
{
    static const TCHAR* Fields[] = {
        TEXT("actorName"),
        TEXT("actorNames"),
        TEXT("sourceActors"),
        TEXT("sourceClasses"),
        TEXT("clearSources")
    };
    for (const TCHAR* Field : Fields)
        if (Payload->HasField(Field)) return true;
    return false;
}

void CountSources(UTakeRecorderSources* Sources, int32& OutSourceCount, int32& OutValidSourceCount)
{
    OutSourceCount = 0;
    OutValidSourceCount = 0;
    if (!Sources) return;
    for (UTakeRecorderSource* Source : Sources->GetSourcesCopy())
    {
        if (!Source) continue;
        ++OutSourceCount;
        if (Source->bEnabled && Source->IsValid()) ++OutValidSourceCount;
    }
}

// Stops Recorder once it has recorded for DurationSeconds after its countdown;
// a recording stopped or replaced sooner is left alone.
void StopTakeRecordingAfter(UTakeRecorder* Recorder, double DurationSeconds)
{
    // Counted from the start on the recorder's own clock, its world's time, which it records by: the world clamps each
    // frame, so on a slow editor that time runs far behind the wall clock, and a wall-clock stop counted from the call
    // cut the take to a frame or two.
    const TWeakObjectPtr<UTakeRecorder> WeakRecorder(Recorder);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
        [WeakRecorder, DurationSeconds, StartedAt = -1.0](float) mutable
        {
            UTakeRecorder* Active = WeakRecorder.Get();
            if (!Active || UTakeRecorderBlueprintLibrary::GetActiveRecorder() != Active) return false;
            // The world it records (UTakeRecorder keeps its GetWorld override private; UObject's is the same call).
            const UWorld* World = static_cast<const UObject*>(Active)->GetWorld();
            if (Active->GetState() != ETakeRecorderState::Started || !World) return true;
            StartedAt = StartedAt < 0.0 ? World->GetUnpausedTimeSeconds() : StartedAt;
            if (World->GetUnpausedTimeSeconds() - StartedAt < DurationSeconds) return true;
            UTakeRecorderBlueprintLibrary::StopRecording();
            return false;
        }));
}

}

bool RestoreTakeRecorderSources(
    UTakeRecorderSources* Sources,
    const TArray<TStrongObjectPtr<UTakeRecorderSource>>& SourceSnapshots)
{
    if (!Sources) return false;
    for (UTakeRecorderSource* Source : Sources->GetSourcesCopy())
        Sources->RemoveSource(Source);
    for (const TStrongObjectPtr<UTakeRecorderSource>& Snapshot :
         SourceSnapshots)
    {
        // A copy of the snapshot, its saved properties set on the new source as they are and its subobjects (an actor
        // source's recorded property map and the maps of its components, all outered to the source) moved into it, so
        // the new source owns them as the original did. CopyPropertiesForUnrelatedObjects duplicates only the map:
        // the component maps it lists, outered to the old source, were cleared to null, and the panel's next
        // duplicate of the source crashed on them (UActorRecorderPropertyMap::UpdateCachedValues).
        UTakeRecorderSource* Copy = Snapshot.IsValid()
            ? DuplicateObject<UTakeRecorderSource>(Snapshot.Get(), GetTransientPackage()) : nullptr;
        UTakeRecorderSource* Restored = Copy ? Sources->AddSource(Snapshot->GetClass()) : nullptr;
        if (!Restored) return false;
        for (TFieldIterator<FProperty> It(Restored->GetClass()); It; ++It)
            if (!It->HasAnyPropertyFlags(CPF_Transient | CPF_DuplicateTransient))
                It->CopyCompleteValue_InContainer(Restored, Copy);
        TArray<UObject*> Owned;
        GetObjectsWithOuter(Copy, Owned, MCP_GET_OBJECTS_NO_NESTED);
        for (UObject* Sub : Owned)
            Sub->Rename(*MakeUniqueObjectName(Restored, Sub->GetClass(), Sub->GetFName()).ToString(), Restored,
                REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
    }
    return true;
}

TArray<TStrongObjectPtr<UTakeRecorderSource>> CaptureTakeRecorderSources(
    UTakeRecorderSources* Sources)
{
    TArray<TStrongObjectPtr<UTakeRecorderSource>> Snapshots;
    if (!Sources) return Snapshots;
    for (UTakeRecorderSource* Source : Sources->GetSourcesCopy())
    {
        // Duplicated whole, with the subobjects it owns: a property copy shared the source's own.
        UTakeRecorderSource* Snapshot = Source
            ? DuplicateObject<UTakeRecorderSource>(Source, GetTransientPackage()) : nullptr;
        if (!Snapshot) continue;
        Snapshots.Emplace(Snapshot);
    }
    return Snapshots;
}

bool HandleCreateTakeRecorderPanel(UEngineWireSubsystem* Subsystem, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket, UTakeRecorderPanel* Panel)
{
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetBoolField(TEXT("panelOpen"), Panel->IsPanelOpen());
    Result->SetStringField(TEXT("mode"), McpEnumName(Panel->GetMode()));
    if (ULevelSequence* Sequence = Panel->GetLevelSequence())
        Result->SetStringField(TEXT("sequencePath"), Sequence->GetPathName());
    const FFrameRate FrameRate = Panel->GetFrameRate();
    Result->SetNumberField(TEXT("frameRate"), FrameRate.AsDecimal());
    Result->SetNumberField(TEXT("frameRateNumerator"), FrameRate.Numerator);
    Result->SetNumberField(TEXT("frameRateDenominator"), FrameRate.Denominator);
    const UTakeRecorderSources* Sources = Panel->GetSources();
    Result->SetNumberField(
        TEXT("sourceCount"),
        Sources ? Sources->GetSourcesCopy().Num() : 0);
    if (const UTakeMetaData* MetaData = Panel->GetTakeMetaData())
        Result->SetBoolField(
            TEXT("frameRateFromTimecode"),
            MetaData->GetFrameRateFromTimecode());
    Subsystem->SendAutomationResponse(RequestingSocket, RequestId, true, TEXT("Take Recorder panel is open"), Result);
    return true;
}

bool HandleStartTakeRecording(UEngineWireSubsystem* Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket, UTakeRecorderPanel* Panel, const FTakeRecorderPanelSnapshot& PanelSnapshot, bool& OutSucceeded)
{
    OutSucceeded = false;
    if (UTakeRecorderBlueprintLibrary::GetActiveRecorder())
    {
        Subsystem->SendAutomationError(RequestingSocket, RequestId, TEXT("Take Recorder already has an active recording"), TEXT("ALREADY_RECORDING"));
        return true;
    }
    double DurationSeconds = 0.0;
    const bool bHasDuration = Payload->HasField(TEXT("duration"));
    if (bHasDuration && (!Payload->TryGetNumberField(TEXT("duration"), DurationSeconds) ||
                         !FMath::IsFinite(DurationSeconds) || DurationSeconds <= 0.0 || DurationSeconds > 86400.0))
    {
        Subsystem->SendAutomationError(RequestingSocket, RequestId, TEXT("duration must be a number of seconds above 0 and at most 86400"), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    int32 AddedSources = 0;
    int32 RequestedSources = 0;
    FString SourceErrorCode;
    FString SourceError;
    UTakeRecorderSources* OriginalSourcesOwner =
        Panel ? Panel->GetSources() : nullptr;
    TArray<TStrongObjectPtr<UTakeRecorderSource>> OriginalSourceSnapshots =
        CaptureTakeRecorderSources(OriginalSourcesOwner);
    const bool bHasSourceConfiguration =
        HasSourceConfigurationRequest(Payload);
    if (bHasSourceConfiguration &&
        !ConfigureSources(
            Panel, Payload, AddedSources, RequestedSources,
            SourceErrorCode, SourceError))
    {
        Subsystem->SendAutomationError(
            RequestingSocket, RequestId, SourceError, SourceErrorCode);
        return true;
    }
    ULevelSequence* LevelSequence = Panel->GetLevelSequence();
    UTakeRecorderSources* Sources = LevelSequence ? LevelSequence->FindMetaData<UTakeRecorderSources>() : Panel->GetSources();
    int32 SourceCount = 0;
    int32 ValidSourceCount = 0;
    CountSources(Sources, SourceCount, ValidSourceCount);
    if (!LevelSequence || !Sources || ValidSourceCount == 0)
    {
        const bool bSourcesRestored =
            !bHasSourceConfiguration ||
            RestoreTakeRecorderSources(
                OriginalSourcesOwner, OriginalSourceSnapshots);
        if (!bSourcesRestored)
        {
            Subsystem->SendAutomationError(
                RequestingSocket, RequestId,
                TEXT("Take Recorder sources could not be restored after start failed"),
                TEXT("SOURCE_ROLLBACK_FAILED"));
            return true;
        }
        TSharedPtr<FJsonObject> Details = McpHandlerUtils::CreateResultObject();
        Details->SetBoolField(TEXT("hasSequence"), LevelSequence != nullptr);
        Details->SetNumberField(TEXT("sourceCount"), SourceCount);
        Details->SetNumberField(TEXT("validSourceCount"), ValidSourceCount);
        Details->SetNumberField(TEXT("requestedSources"), RequestedSources);
        Details->SetNumberField(TEXT("addedSources"), AddedSources);
        Details->SetBoolField(TEXT("sourcesRestored"), bSourcesRestored);
        Subsystem->SendAutomationResponse(RequestingSocket, RequestId, false, TEXT("Take Recorder has no valid enabled sources"), Details, TEXT("CANNOT_START_RECORDING"));
        return true;
    }
    FTakeRecorderParameters Parameters = UTakeRecorderBlueprintLibrary::GetDefaultParameters();
#if MCP_HAS_TAKE_RECORDER_OPEN_SEQUENCER
    Parameters.bOpenSequencer = false;
#endif
    Parameters.TakeRecorderMode = Panel->GetMode() == ETakeRecorderPanelMode::RecordingInto ? ETakeRecorderMode::RecordIntoSequence : ETakeRecorderMode::RecordNewSequence;
#if MCP_HAS_TAKE_RECORDER_START_FRAME
    Parameters.StartFrame = LevelSequence->GetMovieScene()->GetPlaybackRange().GetLowerBoundValue();
#endif
    UTakeRecorder* Recorder = UTakeRecorderBlueprintLibrary::StartRecording(LevelSequence, Sources, Panel->GetTakeMetaData(), Parameters);
    if (!Recorder)
    {
        if (bHasSourceConfiguration &&
            !RestoreTakeRecorderSources(
                OriginalSourcesOwner, OriginalSourceSnapshots))
        {
            Subsystem->SendAutomationError(
                RequestingSocket, RequestId,
                TEXT("Take Recorder sources could not be restored after start failed"),
                TEXT("SOURCE_ROLLBACK_FAILED"));
            return true;
        }
        Subsystem->SendAutomationError(RequestingSocket, RequestId, TEXT("Take Recorder did not create an active recorder"), TEXT("NOT_AVAILABLE"));
        return true;
    }
    const double WaitSeconds = Recorder->GetCountdownSeconds() + TakeRecorderStartGraceSeconds;
    TSharedRef<FTakeRecorderStartRollbackState> RollbackState =
        MakeShared<FTakeRecorderStartRollbackState>();
    RollbackState->Panel = Panel;
    RollbackState->Sources = OriginalSourcesOwner;
    RollbackState->PanelSnapshot = PanelSnapshot;
    RollbackState->SourceSnapshots =
        MoveTemp(OriginalSourceSnapshots);
    RollbackState->bRestoreSources = bHasSourceConfiguration;
    if (bHasDuration) StopTakeRecordingAfter(Recorder, DurationSeconds);
    SendStartRecordingResult(
        TWeakObjectPtr<UEngineWireSubsystem>(Subsystem),
        TWeakObjectPtr<UTakeRecorder>(Recorder), RequestId, RequestingSocket,
        WaitSeconds, RollbackState);
    OutSucceeded = true;
    return true;
}

bool HandleStopTakeRecording(UEngineWireSubsystem* Subsystem, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    UTakeRecorder* Recorder = UTakeRecorderBlueprintLibrary::GetActiveRecorder();
    if (!Recorder || Recorder->GetState() != ETakeRecorderState::Started)
    {
        Subsystem->SendAutomationError(
            RequestingSocket, RequestId,
            Recorder
                ? FString::Printf(
                    TEXT("Take Recorder is not recording (state: %s)"),
                    *GetRecorderStateName(Recorder))
                : TEXT("Take Recorder is not recording"),
            TEXT("NOT_RECORDING"));
        return true;
    }
    ULevelSequence* Sequence = Recorder->GetSequence();
    UTakeRecorderBlueprintLibrary::StopRecording();
    TSharedPtr<FJsonObject> Result =
        MakeStoppedRecordingResult(Recorder, Sequence);
    const bool bHasRecordedData =
        Result->GetBoolField(TEXT("hasRecordedData"));
    Subsystem->SendAutomationResponse(
        RequestingSocket, RequestId, bHasRecordedData,
        bHasRecordedData
            ? TEXT("Take recording stopped with recorded sequence data")
            : TEXT("Take Recorder stopped without recorded sequence data"),
        Result,
        bHasRecordedData ? FString() : TEXT("RECORDING_OUTPUT_EMPTY"));
    return true;
}
#endif
}
