#include "Domains/Sequence/RecordReplay/McpSeqTakeRecorderInternal.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Reflection/McpEnumName.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
#if MCP_HAS_MOVIE_SCENE_SHOT_METADATA
#include "MetaData/MovieSceneShotMetaData.h"
#endif
#include "MovieScene.h"
#include "UObject/Package.h"

namespace McpSequenceRecordReplay
{
#if MCP_SEQUENCE_HAS_TAKE_RECORDER_API
namespace
{
struct FTakeRecorderStartWaitState
{
    bool bCompleted = false;
    TWeakObjectPtr<UTakeRecorder> Recorder;
    TSharedPtr<FTakeRecorderStartRollbackState> RollbackState;
    FTSTicker::FDelegateHandle TickerHandle;
};

bool RollBackTakeRecorderStart(
    const TSharedPtr<FTakeRecorderStartRollbackState>& RollbackState)
{
    if (!RollbackState.IsValid()) return false;
    if (RollbackState->bRollbackAttempted)
        return RollbackState->bRollbackSucceeded;
    RollbackState->bRollbackAttempted = true;
    const bool bSourcesRestored =
        !RollbackState->bRestoreSources ||
        RestoreTakeRecorderSources(
            RollbackState->Sources.Get(),
            RollbackState->SourceSnapshots);
    const bool bPanelRestored =
        RestoreTakeRecorderPanelSnapshot(
            RollbackState->Panel.Get(),
            RollbackState->PanelSnapshot);
    RollbackState->bRollbackSucceeded =
        bSourcesRestored && bPanelRestored;
    return RollbackState->bRollbackSucceeded;
}

void CancelTakeRecorderStart(
    TSharedRef<FTakeRecorderStartWaitState> State)
{
    if (State->bCompleted) return;
    State->bCompleted = true;
    if (State->TickerHandle.IsValid())
    {
        FTSTicker::GetCoreTicker().RemoveTicker(State->TickerHandle);
        State->TickerHandle = FTSTicker::FDelegateHandle();
    }
    UTakeRecorder* Recorder = State->Recorder.Get();
    if (Recorder &&
        UTakeRecorderBlueprintLibrary::GetActiveRecorder() == Recorder)
    {
        UTakeRecorderBlueprintLibrary::CancelRecording();
    }
    RollBackTakeRecorderStart(State->RollbackState);
}

void SendTakeRecorderStartFailure(
    UEngineWireSubsystem* Subsystem,
    TSharedPtr<FMcpBridgeWebSocket> Socket,
    const FString& RequestId,
    const FString& Message,
    const FString& ErrorCode,
    TSharedRef<FTakeRecorderStartWaitState> State)
{
    const bool bRolledBack =
        RollBackTakeRecorderStart(State->RollbackState);
    TSharedPtr<FJsonObject> Result =
        McpHandlerUtils::CreateResultObject();
    Result->SetBoolField(TEXT("rolledBack"), bRolledBack);
    Subsystem->SendAutomationResponse(
        Socket, RequestId, false,
        bRolledBack
            ? Message
            : TEXT("Take Recorder start failed and configuration rollback failed"),
        Result,
        bRolledBack ? ErrorCode : TEXT("START_ROLLBACK_FAILED"));
}

void AddRecordingAssetPaths(
    const TSharedPtr<FJsonObject>& Result,
    const ULevelSequence* Sequence)
{
    const FString SequencePackagePath =
        Sequence && Sequence->GetOutermost()
            ? Sequence->GetOutermost()->GetName()
            : FString();
    Result->SetStringField(
        TEXT("sequencePackagePath"), SequencePackagePath);
    Result->SetStringField(
        TEXT("subsceneFolderPath"),
        SequencePackagePath.IsEmpty()
            ? FString()
            : SequencePackagePath + TEXT("_Subscenes"));
}
}

FString GetRecorderStateName(const UTakeRecorder* Recorder)
{
    return Recorder
        ? McpEnumName(Recorder->GetState())
        : TEXT("Unavailable");
}

TSharedPtr<FJsonObject> MakeStartedRecordingResult(UTakeRecorder* Recorder)
{
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(
        TEXT("sequencePath"),
        Recorder && Recorder->GetSequence()
            ? Recorder->GetSequence()->GetPathName()
            : FString());
    AddRecordingAssetPaths(
        Result, Recorder ? Recorder->GetSequence() : nullptr);
    Result->SetStringField(TEXT("state"), GetRecorderStateName(Recorder));
    Result->SetBoolField(
        TEXT("recording"),
        Recorder && Recorder->GetState() == ETakeRecorderState::Started);
    Result->SetNumberField(
        TEXT("countdownSeconds"),
        Recorder ? Recorder->GetCountdownSeconds() : 0.0f);
    return Result;
}

void SendStartRecordingResult(
    TWeakObjectPtr<UEngineWireSubsystem> WeakSubsystem,
    TWeakObjectPtr<UTakeRecorder> WeakRecorder,
    const FString& RequestId,
    TSharedPtr<FMcpBridgeWebSocket> Socket,
    double WaitSeconds,
    TSharedRef<FTakeRecorderStartRollbackState> RollbackState)
{
    UEngineWireSubsystem* Subsystem = WeakSubsystem.Get();
    if (!Subsystem) return;
    TSharedRef<FTakeRecorderStartWaitState> WaitState =
        MakeShared<FTakeRecorderStartWaitState>();
    WaitState->Recorder = WeakRecorder;
    WaitState->RollbackState = RollbackState;
    if (!Subsystem->RegisterAutomationRequestCancellation(
            RequestId,
            [WaitState]() { CancelTakeRecorderStart(WaitState); }))
    {
        CancelTakeRecorderStart(WaitState);
        return;
    }
    WaitState->TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
        FTickerDelegate::CreateLambda(
            // The wait runs on the recorder's own clock, its world's time, which its countdown ticks down by: the world
            // clamps a frame to its MaxUndilatedFrameTime, so on a slow editor the countdown runs far behind the wall
            // clock, and a wall-clock wait gave up with most of it left. A world that stops ticking ends it at 120 s.
            [WaitState, WeakSubsystem, WeakRecorder, RequestId, Socket, WaitSeconds,
             Started = -1.0, WallLimit = FPlatformTime::Seconds() + 120.0](float) mutable
            {
                if (WaitState->bCompleted) return false;
                UEngineWireSubsystem* Subsystem = WeakSubsystem.Get();
                UTakeRecorder* Recorder = WeakRecorder.Get();
                if (!Subsystem) return false;
                if (!Recorder)
                {
                    WaitState->bCompleted = true;
                    Subsystem->RunLatentReply(RequestId, TEXT("manage_sequence start_recording"), [Subsystem, Socket, RequestId, WaitState]() {
                        SendTakeRecorderStartFailure(
                            Subsystem,
                            Socket, RequestId,
                            TEXT("Take Recorder was released before recording started"),
                            TEXT("RECORDING_START_FAILED"), WaitState);
                    });
                    return false;
                }
                const ETakeRecorderState State = Recorder->GetState();
                if (State == ETakeRecorderState::Started)
                {
                    WaitState->bCompleted = true;
                    const TSharedPtr<FJsonObject> Result = MakeStartedRecordingResult(Recorder);
                    Subsystem->RunLatentReply(RequestId, TEXT("manage_sequence start_recording"), [Subsystem, Socket, RequestId, Result]() {
                        Subsystem->SendAutomationResponse(Socket, RequestId, true, TEXT("Take recording started"), Result);
                    });
                    return false;
                }
                if (State == ETakeRecorderState::Stopped ||
                    State == ETakeRecorderState::Cancelled)
                {
                    WaitState->bCompleted = true;
                    Subsystem->RunLatentReply(RequestId, TEXT("manage_sequence start_recording"), [Subsystem, Socket, RequestId, WaitState]() {
                        SendTakeRecorderStartFailure(
                            Subsystem,
                            Socket, RequestId,
                            TEXT("Take Recorder stopped before recording began"),
                            TEXT("RECORDING_START_FAILED"), WaitState);
                    });
                    return false;
                }
                const UWorld* World = static_cast<const UObject*>(Recorder)->GetWorld(); // its own GetWorld is private
                const double Now = World ? World->GetUnpausedTimeSeconds() : 0.0;
                Started = Started < 0.0 ? Now : Started;
                if (Now - Started >= WaitSeconds || FPlatformTime::Seconds() >= WallLimit)
                {
                    WaitState->bCompleted = true;
                    const FString Stuck = FString::Printf(TEXT("Timed out waiting for Take Recorder to start: it was %s with %.1f s of countdown left"),
                        *GetRecorderStateName(Recorder), Recorder->GetCountdownSeconds());
                    if (UTakeRecorderBlueprintLibrary::GetActiveRecorder() == Recorder)
                        UTakeRecorderBlueprintLibrary::CancelRecording();
                    Subsystem->RunLatentReply(RequestId, TEXT("manage_sequence start_recording"), [Subsystem, Socket, RequestId, Stuck, WaitState]() {
                        SendTakeRecorderStartFailure(
                            Subsystem,
                            Socket, RequestId,
                            Stuck,
                            TEXT("RECORDING_START_TIMEOUT"), WaitState);
                    });
                    return false;
                }
                return true;
            }));
}

TSharedPtr<FJsonObject> MakeStoppedRecordingResult(
    UTakeRecorder* Recorder,
    ULevelSequence* Sequence)
{
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(
        TEXT("sequencePath"), Sequence ? Sequence->GetPathName() : FString());
    AddRecordingAssetPaths(Result, Sequence);
    Result->SetStringField(TEXT("state"), GetRecorderStateName(Recorder));
    Result->SetBoolField(TEXT("recording"), false);
    bool bIsRecorded = false;
    int32 BindingCount = 0;
    int32 TrackCount = 0;
    if (Sequence)
    {
#if MCP_HAS_MOVIE_SCENE_SHOT_METADATA
        if (const UMovieSceneShotMetaData* MetaData =
                Sequence->FindMetaData<UMovieSceneShotMetaData>())
            bIsRecorded = MetaData->GetIsRecorded().Get(false);
#endif
        if (const UMovieScene* MovieScene = Sequence->GetMovieScene())
        {
            BindingCount = MovieScene->GetBindings().Num();
            TrackCount = MCP_GET_MOVIESCENE_TRACKS(MovieScene).Num();
            for (const FMovieSceneBinding& Binding : MovieScene->GetBindings())
                TrackCount += Binding.GetTracks().Num();
        }
#if !MCP_HAS_MOVIE_SCENE_SHOT_METADATA
        bIsRecorded = BindingCount > 0 || TrackCount > 0;
#endif
    }
    Result->SetBoolField(TEXT("isRecorded"), bIsRecorded);
    Result->SetNumberField(TEXT("bindingCount"), BindingCount);
    Result->SetNumberField(TEXT("trackCount"), TrackCount);
    Result->SetBoolField(
        TEXT("hasRecordedData"),
        bIsRecorded && (BindingCount > 0 || TrackCount > 0));
    return Result;
}
#endif
}
