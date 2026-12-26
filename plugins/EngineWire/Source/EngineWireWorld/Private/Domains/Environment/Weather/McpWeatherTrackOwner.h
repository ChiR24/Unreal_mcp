#pragma once
#include "Domains/Sequence/Metadata/McpSequenceOwnership.h"
#include "MovieScene.h"
#include "MovieSceneBinding.h"
#include "MovieSceneTrack.h"
#include "MovieSceneSection.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "LevelSequence.h"

namespace McpWeatherCycle
{
inline FName WeatherPlayerKey(const ULevelSequence& Sequence) { return FName(*(TEXT("EngineWire.Weather.") + Sequence.GetPathName())); }
inline bool CanReplaceCycle(UMovieScene& Scene)
{
    const FName Key(TEXT("EngineWire.WeatherTrack"));
    for (const FMovieSceneBinding& B : AsConst(Scene).GetBindings()) {
        for (UMovieSceneTrack* T : B.GetTracks()) {
            if (!T || McpSequenceOwnership::Get(T, Key) != T->GetPathName()) return false;
            for (UMovieSceneSection* S : T->GetAllSections()) {
                if (!S || McpSequenceOwnership::Get(S, Key) != S->GetPathName()) return false;
                if (auto* Turn = Cast<UMovieScene3DTransformSection>(S)) {
                    if (Turn->GetMask().GetChannels() != EMovieSceneTransformChannel::Rotation) return false;
                    const auto Channels = Turn->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();
                    for (int32 I = 0; I < Channels.Num(); ++I)
                        if ((I < 3 || I > 5) && Channels[I]->GetNumKeys() > 0) return false;
                }
            }
        }
    }
    for (const auto& Mark : Scene.GetMarkedFrames())
        if (Mark.Label.StartsWith(TEXT("weather:")) && McpSequenceOwnership::Get(&Scene, Key) != Scene.GetPathName()) return false;
    return true;
}
inline void MarkCycle(UMovieScene& Scene)
{
    const FName Key(TEXT("EngineWire.WeatherTrack"));
    McpSequenceOwnership::Put(&Scene, Key, Scene.GetPathName());
    for (const FMovieSceneBinding& B : AsConst(Scene).GetBindings()) {
        for (UMovieSceneTrack* T : B.GetTracks()) {
            McpSequenceOwnership::Put(T, Key, T->GetPathName());
            for (UMovieSceneSection* S : T->GetAllSections()) McpSequenceOwnership::Put(S, Key, S->GetPathName());
        }
    }
}
}
