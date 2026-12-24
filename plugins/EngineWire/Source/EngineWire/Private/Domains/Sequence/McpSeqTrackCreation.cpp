#include "Core/Compatibility/McpVersionCompatibility.h"
#include "MovieSceneNameableTrack.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Domains/Sequence/McpSeqEditorSupport.h"
#include "Foundation/BridgeHelpers/Properties/McpPropConsoleVariables.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Tracks/MovieSceneCameraCutTrack.h"

namespace McpSequenceTracks {
bool HandleAddTrack(UEngineWireSubsystem *Subsystem,
                    const FString &RequestId,
                    const TSharedPtr<FJsonObject> &LocalPayload,
                    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
  UMovieScene *MovieScene = nullptr;
  ULevelSequence *Sequence = McpSequence::LoadOrReply(Subsystem, RequestId, RequestingSocket, LocalPayload, TEXT("add_track"), MovieScene);
  if (!Sequence) {
    return true;
  }
  const FString SeqPath = Sequence->GetPathName();

  FString TrackType;
  LocalPayload->TryGetStringField(TEXT("trackType"), TrackType);
  if (TrackType.IsEmpty()) {
    Subsystem->SendAutomationError(
        RequestingSocket, RequestId,
        TEXT("trackType required (e.g., Transform, Animation, Audio, Event)"),
        TEXT("INVALID_ARGUMENT"));
    return true;
  }

  FString TrackName;
  LocalPayload->TryGetStringField(TEXT("trackName"), TrackName);

  FString ActorName;
  LocalPayload->TryGetStringField(TEXT("actorName"), ActorName);

  const FGuid BindingGuid =
      McpSequenceKeyframes::ResolveBindingGuid(MovieScene, FString(), ActorName);
  if (!ActorName.IsEmpty()) {
    if (!BindingGuid.IsValid()) {
      Subsystem->SendAutomationError(
          RequestingSocket, RequestId,
          FString::Printf(TEXT("The sequence does not hold %s yet: add it first (edit_sequence_bindings, edit add_actor)"), *ActorName),
          TEXT("BINDING_NOT_FOUND"));
      return true;
    }
  }

  UMovieSceneTrack *NewTrack = nullptr;
  // "transform" resolved to UMovieSceneTransformTrack, the property-track base,
  // which reports sectionCount 0 and can never hold a section -- so the caller
  // got a dead track and add_keyframe then created a second, correct
  // MovieScene3DTransformTrack beside it. Route the friendly alias to the one
  // that actually animates a bound actor.
  FString ResolvedTrackType = TrackType;
  if (ResolvedTrackType.Equals(TEXT("transform"), ESearchCase::IgnoreCase)) {
    ResolvedTrackType = TEXT("MovieScene3DTransformTrack");
  }
  // UClass names carry no U prefix, so "Audio" and "MovieSceneAudioTrack" are the spellings that can match.
  UClass *TrackClass = ResolveUClass(ResolvedTrackType);
  if (!TrackClass) {
    TrackClass = ResolveUClass(TEXT("MovieScene") + ResolvedTrackType + TEXT("Track"));
  }

  // AddTrack makes the track with NewObject: for an abstract class an engine ensure, nulled out on save.
  if (TrackClass && TrackClass->HasAnyClassFlags(CLASS_Abstract)) {
    Subsystem->SendAutomationError(RequestingSocket, RequestId,
        FString::Printf(TEXT("Track class '%s' is abstract: list_track_types gives the names add_track takes"), *TrackClass->GetName()),
        TEXT("INVALID_CLASS_TYPE"));
    return true;
  }
  if (McpPropConsoleVariables::IsTrackType(TrackClass) && McpCapabilityPrincipal::ActiveRequestIsPathRestricted()) {
    Subsystem->SendAutomationError(RequestingSocket, RequestId,
        TEXT("A console variable track sets the variables its sections name while the sequence plays: every caller's settings, "
             "which a caller held to paths reads but does not set. A caller not held to paths can add one. Nothing was changed."),
        McpAuthorizationCodes::PathNotPermitted);
    return true;
  }
  // A sequence has one camera cut track, in a slot of its own. Added as an ordinary track it played, but Sequencer's and
  // our own cuts passed it by, and the next one made a second track beside it.
  const bool bCameraCuts = TrackClass && TrackClass->IsChildOf(UMovieSceneCameraCutTrack::StaticClass());
  if (const UMovieSceneCameraCutTrack *Cuts = bCameraCuts ? McpSequenceCinematics::CameraCutTrack(*MovieScene) : nullptr) {
    Subsystem->SendAutomationError(RequestingSocket, RequestId,
        FString::Printf(TEXT("The sequence has its camera cut track already (%s): add cuts to it with add_camera_cut_track"), *Cuts->GetName()),
        TEXT("ALREADY_EXISTS"));
    return true;
  }
  if (TrackClass && TrackClass->IsChildOf(UMovieSceneTrack::StaticClass())) {
    // One undo step for the track and its name; AddTrack's own Modify recorded nothing without a transaction.
    FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Add Sequence Track")),
                                            EMcpMutationDurability::EditorStateOnly, {Sequence, MovieScene});
    if (bCameraCuts) {
      NewTrack = MovieScene->AddCameraCutTrack(TrackClass);
    } else if (BindingGuid.IsValid()) {
      NewTrack = MovieScene->AddTrack(TrackClass, BindingGuid);
    } else {
      // An unbound track (an Audio track for cutscene music) is a master track before 5.2.
      NewTrack = MCP_ADD_MOVIESCENE_TRACK(MovieScene, TrackClass);
    }
    // Honour trackName: callers address tracks by the display name they chose.
    if (UMovieSceneNameableTrack *Nameable = (NewTrack && !TrackName.IsEmpty()) ? Cast<UMovieSceneNameableTrack>(NewTrack) : nullptr) {
      Nameable->SetDisplayName(FText::FromString(TrackName));
    }
  } else if (!TrackClass) {
    Subsystem->SendAutomationError(RequestingSocket, RequestId,
        FString::Printf(TEXT("No track type '%s': list_track_types gives the names add_track takes"), *TrackType),
        TEXT("TRACK_CREATION_FAILED"));
    return true;
  } else {
    Subsystem->SendAutomationError(
        RequestingSocket, RequestId,
        FString::Printf(TEXT("Class '%s' is not a UMovieSceneTrack"),
                        *TrackClass->GetName()),
        TEXT("INVALID_CLASS_TYPE"));
    return true;
  }

  if (NewTrack) {
    Sequence->MarkPackageDirty();
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    Resp->SetStringField(TEXT("sequencePath"), SeqPath);
    Resp->SetStringField(TEXT("trackType"), TrackType);
    Resp->SetStringField(TEXT("trackId"), NewTrack->GetName()); // addressable id
    Resp->SetStringField(TEXT("trackClass"), NewTrack->GetClass()->GetName());
    Resp->SetStringField(TEXT("trackPath"), NewTrack->GetPathName());
    // Read back: a track type that takes no name kept its own while the reply named the one asked for.
    Resp->SetStringField(TEXT("trackName"), NewTrack->GetDisplayName().ToString());
    if (!ActorName.IsEmpty()) {
      Resp->SetStringField(TEXT("actorName"), ActorName);
      Resp->SetStringField(TEXT("bindingGuid"), BindingGuid.ToString());
    }
    Subsystem->SendAutomationResponse(RequestingSocket, RequestId, true,
                                      TEXT("Track added successfully"), Resp,
                                      FString());
  } else {
    Subsystem->SendAutomationError(
        RequestingSocket, RequestId,
        FString::Printf(TEXT("Failed to add track of type: %s"), *TrackType),
        TEXT("TRACK_CREATION_FAILED"));
  }
  return true;
}
}
