#include "Domains/Sequence/Cinematics/McpSeqCine.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Sequence/McpSeqEditorSupport.h"
#include "Domains/Sequence/McpSeqPathSecurity.h"
#include "Domains/Sequence/Validation/McpSeqFrameMath.h"
#include "PackageTools.h"

#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#if MCP_HAS_SEQUENCER_SHARED_PLAYBACK_STATE
#include "MovieSceneCommonHelpers.h"
#include "UniversalObjectLocatorResolveParams.h"
#endif
#include "MovieSceneObjectBindingID.h"
#include "MovieScene.h"
#include "MovieSceneTrack.h"
#include "UObject/UnrealType.h"

namespace McpSequenceCinematics {
FString GetString(const TSharedPtr<FJsonObject> &Params, const TCHAR *Name,
                  const TCHAR *Alias) {
  return McpGetFirstStringField(Params, {Name, Alias ? Alias : Name});
}

namespace {
// A refusal's action label: the sub-action that reached the handler (the sequence dispatcher reaches a cinematic
// handler only with one).
FString ActionLabel(const TSharedPtr<FJsonObject> &Params) {
  return GetString(Params, TEXT("action"), TEXT("subAction"));
}
}

FString GetSequencePath(const TSharedPtr<FJsonObject> &Params) {
  FString Path = GetString(Params, TEXT("sequencePath"), TEXT("path"));
  if (!Path.IsEmpty()) {
    return Path;
  }
  return McpSequence::ResolvePath(Params);
}

ULevelSequence *LoadSequence(const TSharedPtr<FJsonObject> &Params,
                             TSharedPtr<FJsonObject> &OutResult) {
  const FString SeqPath = GetSequencePath(Params);
  FString WritablePath;
  FString PathError;
  if (!McpSequencePathSecurity::ValidateWritableAssetPath(
          SeqPath, WritablePath, PathError)) {
    OutResult = MakeResult(false, TEXT("cinematics"), PathError,
                           TEXT("SEQUENCE_PATH_NOT_WRITABLE"));
    return nullptr;
  }
  ULevelSequence *Sequence =
      LoadObject<ULevelSequence>(nullptr, *WritablePath);
  if (!Sequence || !Sequence->GetMovieScene()) {
    OutResult = MakeResult(false, TEXT("cinematics"),
                           FString::Printf(TEXT("%s is no Level Sequence: it does not load as one."), *SeqPath),
                           TEXT("INVALID_SEQUENCE"));
    return nullptr;
  }
  FString FrameError;
  if (!McpSequenceFrameMath::ValidateCinematicFrameRequest(
          Params, Sequence->GetMovieScene(), FrameError)) {
    OutResult = MakeResult(
        false, ActionLabel(Params), FrameError,
        TEXT("INVALID_ARGUMENT"));
    return nullptr;
  }

  bool bSave = false;
  UPackage *Package = Sequence->GetOutermost();
  if (Params.IsValid() && Params->TryGetBoolField(TEXT("save"), bSave) &&
      bSave && Package && Package->IsDirty() && !McpSafeAssetSave(Sequence)) {
    OutResult = MakeResult(
        false, ActionLabel(Params),
        TEXT("Existing sequence changes could not be saved; no new mutation "
             "was applied"),
        TEXT("ASSET_PREFLIGHT_SAVE_FAILED"));
    OutResult->SetStringField(TEXT("sequencePath"), Sequence->GetPathName());
    return nullptr;
  }
  return Sequence;
}

void SetSectionRange(UMovieScene *MovieScene, UMovieSceneSection *Section,
                     const TSharedPtr<FJsonObject> &Params,
                     int32 DefaultDuration) {
  if (!Section) {
    return;
  }
  const FFrameNumber Start =
      GetFrame(Params, MovieScene, TEXT("startFrame"));
  const int32 Duration = GetDuration(Params, MovieScene, DefaultDuration);
  FFrameNumber End;
  FString Error;
  if (!McpSequenceFrameMath::TryAddFrames(Start, Duration, End, Error)) {
    return;
  }
  Section->SetRange(TRange<FFrameNumber>(Start, End));
  double RowIndex = 0.0;
  if (Params.IsValid() && Params->TryGetNumberField(TEXT("rowIndex"), RowIndex)) {
    Section->SetRowIndex(static_cast<int32>(FMath::RoundToInt(RowIndex)));
  }
}

bool ReadBindingGuid(const TSharedPtr<FJsonObject> &Params, FGuid &OutGuid) {
  FString BindingId = GetString(Params, TEXT("bindingGuid"), nullptr);
  return !BindingId.IsEmpty() && FGuid::Parse(BindingId, OutGuid);
}

AActor *ResolveActor(const TSharedPtr<FJsonObject> &Params) {
  FString ActorName = GetString(Params, TEXT("actorName"), TEXT("cameraName"));
  if (ActorName.IsEmpty()) {
    ActorName = GetString(Params, TEXT("actorPath"), nullptr);
  }
  UObject *Object = ActorName.IsEmpty() ? nullptr : McpHandlerUtils::ResolveObjectFromPath(ActorName);
  return Cast<AActor>(Object);
}

UObject *GetBindingTemplate(UMovieScene *MovieScene, const FGuid &Guid) {
  if (!MovieScene) return nullptr;
  if (const FMovieScenePossessable *Possessable = MovieScene->FindPossessable(Guid)) {
    if (const UClass *BoundClass = Possessable->GetPossessedObjectClass()) {
      return BoundClass->GetDefaultObject();
    }
  }
  FMovieSceneSpawnable *Spawnable = MovieScene->FindSpawnable(Guid);
  return Spawnable ? Spawnable->GetObjectTemplate() : nullptr;
}

FGuid ResolveOrCreateBinding(ULevelSequence *Sequence, AActor *Actor) {
  if (!Sequence || !Actor || !Sequence->GetMovieScene()) {
    return FGuid();
  }
  const FGuid ExistingBinding = FindExistingBinding(Sequence, Actor, Actor->GetWorld());
  if (ExistingBinding.IsValid()) {
    return ExistingBinding;
  }
  UMovieScene *MovieScene = Sequence->GetMovieScene();
  const FGuid BindingGuid = MovieScene->AddPossessable(Actor->GetActorLabel(), Actor->GetClass());
  if (BindingGuid.IsValid()) {
    // The binding references live on the sequence; recorded for undo before the bind, as the Sequencer does.
    Sequence->Modify();
    Sequence->BindPossessableObject(BindingGuid, *Actor, Actor->GetWorld());
    MovieScene->Modify();
  }
  return BindingGuid;
}

FGuid BindComponentUnderActor(ULevelSequence *Sequence, const FGuid &ParentGuid, UActorComponent *Component,
                              UObject *Context) {
  UMovieScene *MovieScene = Sequence->GetMovieScene();
  const FGuid Guid = MovieScene->AddPossessable(Component->GetName(), Component->GetClass());
  if (FMovieScenePossessable *Possessable = MovieScene->FindPossessable(Guid)) {
#if MCP_HAS_POSSESSABLE_PARENT_OWNER
    Possessable->SetParent(ParentGuid, MovieScene);
#else
    Possessable->SetParent(ParentGuid);
#endif
  }
  Sequence->Modify();
  Sequence->BindPossessableObject(Guid, *Component, Context);
  return Guid;
}

FGuid ResolveRequestBinding(const TSharedPtr<FJsonObject> &Params, ULevelSequence *Sequence, FNewBinding &New) {
  FGuid Guid;
  if (!ReadBindingGuid(Params, Guid))
    Guid = BindActor(Sequence, ResolveActor(Params), New);
  return Guid;
}

bool LoadSequenceAndBinding(const TSharedPtr<FJsonObject> &Params, const TCHAR *Action,
                            ULevelSequence *&OutSequence, FGuid &OutGuid,
                            TSharedPtr<FJsonObject> &OutResult, FNewBinding &New) {
  OutSequence = LoadSequence(Params, OutResult);
  if (!OutSequence || !CheckRequestedBinding(Params, OutSequence->GetMovieScene(), Action, OutResult))
    return false;
  OutGuid = ResolveRequestBinding(Params, OutSequence, New);
  if (OutGuid.IsValid())
    return true;
  // Which of the two failed: a bindingGuid that parsed would have been taken, so one sent is no GUID.
  const FString GuidText = GetString(Params, TEXT("bindingGuid"), nullptr);
  FString ActorName = GetString(Params, TEXT("actorName"), TEXT("cameraName"));
  if (ActorName.IsEmpty())
    ActorName = GetString(Params, TEXT("actorPath"), nullptr);
  OutResult = !GuidText.IsEmpty()
      ? MakeResult(false, Action, FString::Printf(TEXT("bindingGuid '%s' is not a GUID."), *GuidText), TEXT("INVALID_ARGUMENT"))
      : ActorName.IsEmpty()
      ? MakeResult(false, Action, TEXT("actorName or bindingGuid is required"), TEXT("INVALID_ARGUMENT"))
      : MakeResult(false, Action, ResolveActor(Params)
            ? FString::Printf(TEXT("%s could not be bound to the sequence."), *ActorName)
            : FString::Printf(TEXT("No actor %s in the level."), *ActorName),
                   ResolveActor(Params) ? TEXT("BINDING_FAILED") : TEXT("ACTOR_NOT_FOUND"));
  return false;
}

FGuid FindExistingBinding(ULevelSequence *Sequence, UObject *Object,
                          UObject *Context) {
  if (!Sequence || !Object || !Context)
    return FGuid();
#if MCP_HAS_SEQUENCER_SHARED_PLAYBACK_STATE
  return Sequence->FindBindingFromObject(
      Object, MovieSceneHelpers::CreateTransientSharedPlaybackState(
                  Context, Sequence));
#else
  return Sequence->FindBindingFromObject(Object, Context);
#endif
}

void LocateBindingObjects(ULevelSequence *Sequence, const FGuid &BindingGuid, UObject *Context,
                          TArray<UObject *, TInlineAllocator<1>> &OutObjects) {
  if (!Sequence || !Context)
    return;
#if MCP_HAS_SEQUENCER_SHARED_PLAYBACK_STATE
  Sequence->LocateBoundObjects(BindingGuid, UE::UniversalObjectLocator::FResolveParams(Context),
                               MovieSceneHelpers::CreateTransientSharedPlaybackState(Context, Sequence), OutObjects);
#elif MCP_HAS_SEQUENCE_LOCATE_BY_RESOLVE_PARAMS
  Sequence->LocateBoundObjects(BindingGuid, UE::UniversalObjectLocator::FResolveParams(Context), OutObjects);
#else
  Sequence->LocateBoundObjects(BindingGuid, Context, OutObjects);
#endif
  // A deleted actor stays findable by its path until garbage collection: it is not what the binding finds.
  OutObjects.RemoveAll([](const UObject *Object) { return !IsValid(Object); });
}

UMovieSceneTrack *AddTrackForBinding(UMovieScene *MovieScene, UClass *TrackClass,
                                     const FGuid &BindingGuid) {
  if (!MovieScene || !TrackClass) {
    return nullptr;
  }
  return BindingGuid.IsValid() ? MovieScene->AddTrack(TrackClass, BindingGuid)
                               : MCP_ADD_MOVIESCENE_TRACK(MovieScene, TrackClass);
}

void RemoveTrackAfterSectionFailure(UMovieScene *MovieScene,
                                    UMovieSceneTrack *Track,
                                    bool bTrackCreated) {
  if (MovieScene && Track && bTrackCreated)
    MCP_REMOVE_MOVIESCENE_TRACK(MovieScene, *Track);
}

UMovieSceneSection *AddTrackSection(UMovieScene *MovieScene, UMovieSceneTrack *Track, bool bTrackCreated) {
  UMovieSceneSection *Section = Track ? Track->CreateNewSection() : nullptr;
  if (Section) {
    // The engine's AddSection leaves the track's signature as it was: Modify first (see McpSeqSections.cpp).
    Track->Modify();
    Track->AddSection(*Section);
  } else {
    RemoveTrackAfterSectionFailure(MovieScene, Track, bTrackCreated);
  }
  return Section;
}

bool MaybeSaveSequence(ULevelSequence *Sequence,
                       const TSharedPtr<FJsonObject> &Params,
                       TSharedPtr<FJsonObject> &OutResult) {
  bool bSave = false;
  if (!Sequence || !Params.IsValid() ||
      !Params->TryGetBoolField(TEXT("save"), bSave) || !bSave) {
    return true;
  }
  if (McpSafeAssetSave(Sequence)) {
    return true;
  }

  const FString SequencePath = Sequence->GetPathName();
  bool bRolledBack = false;
  FString RollbackError;
  UPackage *Package = Sequence->GetOutermost();
  if (Package) {
    FString PackageFilename;
    if (Package->HasAnyPackageFlags(PKG_NewlyCreated) &&
        FPackageName::TryConvertLongPackageNameToFilename(
            Package->GetName(), PackageFilename,
            FPackageName::GetAssetPackageExtension()) &&
        IFileManager::Get().FileExists(
            *FPaths::ConvertRelativePathToFull(PackageFilename))) {
      Package->ClearPackageFlags(PKG_NewlyCreated);
    }
    FText ReloadError;
    TArray<UPackage *> PackagesToReload{Package};
    bRolledBack = UPackageTools::ReloadPackages(
        PackagesToReload, ReloadError,
        EReloadPackagesInteractionMode::AssumePositive);
    RollbackError = ReloadError.ToString();
  }

  OutResult = MakeResult(
      false, ActionLabel(Params),
      bRolledBack
          ? TEXT("The sequence could not be saved; the in-memory mutation was "
                 "rolled back")
          : TEXT("The sequence could not be saved and its in-memory mutation "
                 "could not be rolled back"),
      TEXT("ASSET_SAVE_FAILED"));
  OutResult->SetStringField(TEXT("sequencePath"), SequencePath);
  OutResult->SetBoolField(TEXT("rolledBack"), bRolledBack);
  if (!bRolledBack && !RollbackError.IsEmpty()) {
    OutResult->SetStringField(TEXT("rollbackError"), RollbackError);
  }
  return false;
}
}
