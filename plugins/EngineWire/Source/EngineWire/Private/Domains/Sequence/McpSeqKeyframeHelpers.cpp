#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Sequence/McpSeqEditorSupport.h"

#include "Components/SceneComponent.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "LevelSequence.h"
#include "MovieSceneCommonHelpers.h"
#include "Tracks/MovieSceneVisibilityTrack.h"
#include "UObject/UnrealType.h"

namespace McpSequenceKeyframes {
FGuid ResolveBindingGuid(UMovieScene *MovieScene, const FString &BindingIdStr,
                         const FString &ActorName) {
  FGuid BindingGuid;
  if (!BindingIdStr.IsEmpty()) {
    FGuid::Parse(BindingIdStr, BindingGuid);
  } else if (!ActorName.IsEmpty()) {
    for (const FMovieSceneBinding &Binding :
         const_cast<const UMovieScene *>(MovieScene)->GetBindings()) {
      FString BindingName = GetBindingName(MovieScene, Binding.GetObjectGuid());

      if (BindingName.Equals(ActorName, ESearchCase::IgnoreCase)) {
        if (BindingGuid.IsValid()) return FGuid();
        BindingGuid = Binding.GetObjectGuid();
      }
    }
  }
  return BindingGuid;
}

bool ReadKeyInterpolation(const TSharedPtr<FJsonObject> &Payload, ERichCurveInterpMode &OutMode) {
  FString Name = TEXT("auto");
  Payload->TryGetStringField(TEXT("interpolation"), Name);
  OutMode = Name.Equals(TEXT("linear"), ESearchCase::IgnoreCase)     ? RCIM_Linear
            : Name.Equals(TEXT("constant"), ESearchCase::IgnoreCase) ? RCIM_Constant
                                                                     : RCIM_Cubic;
  return OutMode != RCIM_Cubic || Name.Equals(TEXT("auto"), ESearchCase::IgnoreCase);
}

UMovieSceneSection *FindOrAddKeySection(UMovieScene *MovieScene, UMovieScenePropertyTrack *Track,
                                        FFrameNumber TickFrame, bool *bOutAdded) {
  bool bSectionAdded = false;
  UMovieSceneSection *Section = nullptr;
  if (Track) {
    // FindOrAddSection adds a section without Modify, so undo would keep it: record the track first.
    Track->Modify();
    // The section the frame falls in, else the one before it (or the first after), stretched to it below; only a track
    // without any gets a new one. Not FindOrExtendSection: it lays the section added last over the others.
    Section = MovieSceneHelpers::FindNearestSectionAtTime(Track->GetAllSections(), TickFrame);
    Section = Section ? Section : Track->FindOrAddSection(TickFrame, bSectionAdded);
  }
  if (bOutAdded) {
    *bOutAdded = bSectionAdded;
  }
  if (!Section) {
    return nullptr;
  }
  Section->Modify();
  // A section added by FindOrAddSection spans the one frame it was asked for, so keys written into it covered no
  // time and never evaluated: add_keyframe reported success and nothing changed. Give a new (or empty) section
  // the sequence's playback range, and grow an existing one to cover a key that lands outside it.
  if (bSectionAdded || Section->GetRange().IsEmpty()) {
    Section->SetRange(MovieScene->GetPlaybackRange());
  }
  if (!Section->GetRange().Contains(TickFrame)) {
    Section->SetRange(TRange<FFrameNumber>::Hull(Section->GetRange(), TRange<FFrameNumber>(TickFrame, TickFrame + 1)));
  }
  return Section;
}

bool AddPropertyKeyframe(UMovieScene *MovieScene, const FGuid &BindingGuid,
                         const FString &PropertyName, FFrameNumber TickFrame,
                         const TSharedPtr<FJsonObject> &LocalPayload,
                         FString &OutMessage, FString &OutErrorCode) {
  const TSharedPtr<FJsonValue> Val = LocalPayload->TryGetField(TEXT("value"));
  const bool bNumber = Val.IsValid() && Val->Type == EJson::Number;
  const bool bBool = Val.IsValid() && Val->Type == EJson::Boolean;
  // Visibility keys the binding's Visibility track (true shows it), which hides through SetActorHiddenInGame so
  // renders honour it; a bool track on the hidden flag only wrote the field and the actor stayed drawn.
  const bool bVisibility = bBool && PropertyName.Equals(TEXT("Visibility"), ESearchCase::IgnoreCase);
  // Any other name is a property of the binding, looked up first: a float track writes a float and a bool track a
  // bool at the property's offset whatever it is (four bytes over an int, or past a byte, an enum or a bitfield up
  // to 5.6; an assert on 5.8).
  // A component's property is keyed on the component's own binding (TrackGuid), made under the actor's when missing.
  FString Path = PropertyName;
  FProperty *Property = nullptr;
  FGuid TrackGuid = BindingGuid;
  McpSequenceCinematics::FNewBinding ComponentBinding;
  if ((bNumber || bBool) && !bVisibility) {
    FString PathError;
    Property = McpSequenceCinematics::ResolveBoundProperty(MovieScene->GetTypedOuter<ULevelSequence>(), BindingGuid, Path,
                                                           TrackGuid, ComponentBinding, PathError);
    if (!Property || !(bNumber ? Property->IsA<FFloatProperty>() || Property->IsA<FDoubleProperty>()
                               : Property->IsA<FBoolProperty>())) {
      OutErrorCode = Property ? TEXT("PROPERTY_TYPE_MISMATCH") : TEXT("PROPERTY_NOT_FOUND");
      OutMessage = Property ? FString::Printf(TEXT("'%s' is a %s, which a %s does not key."), *PropertyName,
                                              *Property->GetCPPType(), bNumber ? TEXT("number") : TEXT("bool"))
                            : FString::Printf(TEXT("'%s' is no property of the binding: %s."), *PropertyName, *PathError);
      return false;
    }
  }
  if (bNumber) {
    // A property track's name is its path (FindTrack by the property's name missed a nested path's track, and every key
    // added another track).
    UMovieSceneFloatTrack *Track = MovieScene->FindTrack<UMovieSceneFloatTrack>(TrackGuid, FName(*Path));
    if (!Track) {
      Track = MovieScene->AddTrack<UMovieSceneFloatTrack>(TrackGuid);
      if (Track)
        Track->SetPropertyNameAndPath(Property->GetFName(), Path);
    }
    UMovieSceneFloatSection *Section = Cast<UMovieSceneFloatSection>(FindOrAddKeySection(MovieScene, Track, TickFrame));
    FMovieSceneFloatChannel *Channel = Section ? Section->GetChannelProxy().GetChannel<FMovieSceneFloatChannel>(0) : nullptr;
    if (!Channel) {
      return false;
    }
    ERichCurveInterpMode Interpolation = RCIM_Cubic;
    ReadKeyInterpolation(LocalPayload, Interpolation);
    FMovieSceneFloatValue Key((float)Val->AsNumber());
    Key.InterpMode = Interpolation;
    Channel->GetData().UpdateOrAddKey(TickFrame, Key);
    // Sequencer recomputes smooth tangents after every key it adds; keys written without it kept flat ones.
    Channel->AutoSetTangents();
    OutMessage = TEXT("Float Keyframe added");
  } else if (bBool) {
    // From 5.4 the Visibility track is no bool track, so the two meet at the property track.
    UMovieScenePropertyTrack *Track =
        bVisibility ? static_cast<UMovieScenePropertyTrack *>(MovieScene->FindTrack<UMovieSceneVisibilityTrack>(BindingGuid))
                    : MovieScene->FindTrack<UMovieSceneBoolTrack>(TrackGuid, FName(*Path));
    if (!Track) {
      Track = bVisibility ? static_cast<UMovieScenePropertyTrack *>(MovieScene->AddTrack<UMovieSceneVisibilityTrack>(BindingGuid))
                          : MovieScene->AddTrack<UMovieSceneBoolTrack>(TrackGuid);
      // Named as Sequencer names its own: an actor's bHidden, a component's bHiddenInGame.
      const bool bComponent = Cast<USceneComponent>(McpSequenceCinematics::GetBindingTemplate(MovieScene, BindingGuid)) != nullptr;
      const FString Name = !bVisibility ? Path : FString(bComponent ? TEXT("bHiddenInGame") : TEXT("bHidden"));
      if (Track)
        Track->SetPropertyNameAndPath(bVisibility ? FName(*Name) : Property->GetFName(), Name);
    }
    UMovieSceneBoolSection *Section = Cast<UMovieSceneBoolSection>(FindOrAddKeySection(MovieScene, Track, TickFrame));
    FMovieSceneBoolChannel *Channel = Section ? Section->GetChannelProxy().GetChannel<FMovieSceneBoolChannel>(0) : nullptr;
    if (!Channel) {
      return false;
    }
    Channel->GetData().UpdateOrAddKey(TickFrame, Val->AsBool());
    OutMessage = bVisibility ? TEXT("Visibility Keyframe added") : TEXT("Bool Keyframe added");
  } else {
    return false;
  }
  ComponentBinding.Keep();
  MovieScene->Modify();
  MovieScene->MarkPackageDirty();
  return true;
}
}
