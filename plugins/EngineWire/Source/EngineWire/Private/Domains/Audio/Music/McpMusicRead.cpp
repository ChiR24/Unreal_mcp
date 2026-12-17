// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/McpMusicSteps.h"

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Modal/McpAudioNumbers.h"
#include "Domains/Audio/Music/McpBeatTrack.h"
#include "Domains/Audio/Music/McpMusicCheck.h"
#include "Domains/Audio/Music/McpMusicGraph.h"
#include "Domains/Audio/Music/McpMusicScore.h"
#include "Components/AudioComponent.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Quartz/AudioMixerClockHandle.h"
#include "Quartz/QuartzSubsystem.h"
#include "Sound/SoundWave.h"

namespace McpMusicSteps
{
bool ReadStem(const FString& Path, double& HeldFrames, McpMusicScore::FStem& Out, FString& OutError, FString& OutCode)
{
    constexpr double MaxHeldFrames = 134217728.0;
    const FString Object = Path.Contains(TEXT(".")) ? Path : Path + TEXT(".") + FPackageName::GetShortName(Path);
    USoundWave* Wave = LoadObject<USoundWave>(nullptr, *Object, nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!Wave)
    {
        OutError = FString::Printf(TEXT("No Sound Wave at %s."), *Path);
        OutCode = TEXT("ASSET_NOT_FOUND");
        return false;
    }
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Wave))
    {
        // Named as asked: a redirector at Path can lead to a wave whose path the caller may not see.
        OutError = FString::Printf(TEXT("The Sound Wave at %s leads outside this caller's paths. Nothing was read or changed."), *Path);
        OutCode = TEXT("PATH_NOT_PERMITTED");
        return false;
    }
    // Its length from the import, known before it is decoded; then what was decoded. The engine before
    // GetImportedSampleRate answers the same count only with the imported PCM itself, copied here once rather than
    // decoded into floats below.
    double ImportedFrames = 0.0;
#if MCP_HAS_SOUNDWAVE_IMPORTED_SAMPLE_RATE_GETTER
    ImportedFrames = double(Wave->Duration) * double(Wave->GetImportedSampleRate());
#else
    {
        TArray<uint8> Pcm;
        uint32 Rate = 0;
        uint16 Channels = 0;
        if (Wave->GetImportedSoundWaveData(Pcm, Rate, Channels) && Channels > 0)
        {
            ImportedFrames = double(Pcm.Num()) / double(sizeof(int16)) / double(Channels);
        }
    }
#endif
    const FString TooLong = FString::Printf(TEXT("With %s the sounds run past %.0f million sample frames in all (about 46 minutes at 48 kHz), more than one request ")
                                            TEXT("decodes: give fewer or shorter ones."), *Wave->GetPathName(), MaxHeldFrames / 1e6);
    if (HeldFrames + ImportedFrames > MaxHeldFrames)
    {
        OutError = TooLong;
        return false;
    }
    if (!McpMusicScore::LoadStem(Wave, Out, OutError))
    {
        return false;
    }
    HeldFrames += Out.Frames;
    OutError = HeldFrames > MaxHeldFrames ? TooLong : FString();
    return HeldFrames <= MaxHeldFrames;
}

// The quantum: "beat", "bar" (default) or "phrase" (phraseBars bars). The crossfade defaults to a beat, or half of one
// on a beat quantum, so it ends before the next change can land; one as long as the quantum is refused.
bool ReadQuantum(const TSharedPtr<FJsonObject>& Payload, McpMusicScore::FScore& Score, FString& OutError)
{
    // mcp-cap: input beatsPerBar (a bar of 1 to 16 beats) phraseBars (a phrase of 1 to 64 bars)
    if (!McpAudioNumbers::ReadWhole(Payload, TEXT("beatsPerBar"), 1, 16, Score.BeatsPerBar, OutError) ||
        !McpAudioNumbers::ReadWhole(Payload, TEXT("phraseBars"), 1, 64, Score.PhraseBars, OutError))
    {
        return false;
    }
    FString Quantum = TEXT("bar");
    Payload->TryGetStringField(TEXT("quantum"), Quantum);
    if (Quantum.Equals(TEXT("beat"), ESearchCase::IgnoreCase))
    {
        Score.QuantumBeats = 1;
    }
    else if (Quantum.Equals(TEXT("bar"), ESearchCase::IgnoreCase))
    {
        Score.QuantumBeats = Score.BeatsPerBar;
    }
    else if (Quantum.Equals(TEXT("phrase"), ESearchCase::IgnoreCase))
    {
        Score.QuantumBeats = Score.BeatsPerBar * Score.PhraseBars;
    }
    else
    {
        OutError = FString::Printf(TEXT("quantum '%s' is not beat, bar or phrase."), *Quantum);
        return false;
    }
    Score.FadeBeats = Score.QuantumBeats > 1 ? 1.0 : 0.5;
    if (!McpAudioNumbers::ReadReal(Payload, TEXT("crossfadeBeats"), McpAudioNumbers::FRange::AtLeast(0.0), Score.FadeBeats, OutError))
    {
        return false;
    }
    if (Score.FadeBeats >= Score.QuantumBeats)
    {
        OutError = FString::Printf(TEXT("crossfadeBeats %g is as long as the quantum (%d beats) or longer: a fade must end before the next change can land."), Score.FadeBeats,
                                   Score.QuantumBeats);
        return false;
    }
    return true;
}

// stems (Sound Wave paths, the order of each state's gains), states [{name, gains}], initialState (name or index).
bool ReadScore(const TSharedPtr<FJsonObject>& Payload, bool bStates, McpMusicScore::FScore& Score, double& OutBpm, FString& OutError, FString& OutCode)
{
    OutCode = TEXT("INVALID_ARGUMENT");
    const TArray<TSharedPtr<FJsonValue>>* Stems = nullptr;
    if (!Payload->TryGetArrayField(TEXT("stems"), Stems) || !Stems || Stems->Num() == 0)
    {
        OutError = TEXT("stems (Sound Wave asset paths of one piece's stems) is required.");
        return false;
    }
    if (Stems->Num() > 16)
    {
        OutError = TEXT("At most 16 stems.");
        return false;
    }
    double HeldFrames = 0.0;
    for (const TSharedPtr<FJsonValue>& Value : *Stems)
    {
        McpMusicScore::FStem Stem;
        if (Value->Type != EJson::String)
        {
            OutError = TEXT("Each stem is a Sound Wave asset path.");
            return false;
        }
        if (!ReadStem(Value->AsString(), HeldFrames, Stem, OutError, OutCode))
        {
            return false;
        }
        // Each stem is its own Wave Player, matched back by the wave it plays: one wave twice (by any spelling) would
        // give two players the proof cannot tell apart.
        if (Score.Stems.ContainsByPredicate([&Stem](const McpMusicScore::FStem& Each) { return Each.Path == Stem.Path; }))
        {
            OutError = FString::Printf(TEXT("stems names %s twice: each stem is a different Sound Wave."), *Stem.Path);
            return false;
        }
        Score.Stems.Add(MoveTemp(Stem));
    }
    if (!ReadQuantum(Payload, Score, OutError))
    {
        return false;
    }
    OutBpm = 0.0;
    if (!McpAudioNumbers::ReadReal(Payload, TEXT("bpm"), McpAudioNumbers::FRange::Closed(30.0, 300.0), OutBpm, OutError))
    {
        return false;
    }
    if (!bStates)
    {
        return true;
    }
    const TArray<TSharedPtr<FJsonValue>>* States = nullptr;
    if (!Payload->TryGetArrayField(TEXT("states"), States) || !States || States->Num() == 0)
    {
        OutError = TEXT("states ([{name, gains: one per stem}]) is required.");
        return false;
    }
    constexpr int32 MostStates = 64; // mcp-cap: input states (each state is a row of every gain table and a request the proof plays)
    if (States->Num() > MostStates)
    {
        OutError = FString::Printf(TEXT("%d states: at most %d."), States->Num(), MostStates);
        return false;
    }
    for (const TSharedPtr<FJsonValue>& Value : *States)
    {
        const TSharedPtr<FJsonObject>* Object = nullptr;
        if (!Value->TryGetObject(Object) || !Object)
        {
            OutError = TEXT("Each state is {name, gains}.");
            return false;
        }
        McpMusicScore::FState State;
        (*Object)->TryGetStringField(TEXT("name"), State.Name);
        if (State.Name.IsEmpty())
        {
            State.Name = FString::Printf(TEXT("State%d"), Score.States.Num());
        }
        const TArray<TSharedPtr<FJsonValue>>* Gains = nullptr;
        if (!(*Object)->TryGetArrayField(TEXT("gains"), Gains) || !Gains || Gains->Num() != Score.Stems.Num())
        {
            OutError = FString::Printf(TEXT("State %s needs gains with one number per stem (%d)."), *State.Name, Score.Stems.Num());
            return false;
        }
        for (const TSharedPtr<FJsonValue>& Gain : *Gains)
        {
            double G = 0.0;
            if (!McpAudioNumbers::AsNumber(Gain, G) || !McpAudioNumbers::FRange::Closed(0.0, 4.0).Holds(G))
            {
                OutError = FString::Printf(TEXT("State %s has a gain that is not a number from 0 to 4 (linear)."), *State.Name);
                return false;
            }
            State.Gains.Add(G);
        }
        for (const McpMusicScore::FState& Other : Score.States)
        {
            if (Other.Name.Equals(State.Name, ESearchCase::IgnoreCase))
            {
                OutError = FString::Printf(TEXT("Two states are named %s."), *State.Name);
                return false;
            }
        }
        Score.States.Add(MoveTemp(State));
    }
    Score.Initial = 0;
    const TSharedPtr<FJsonValue> Initial = Payload->TryGetField(TEXT("initialState"));
    if (Initial.IsValid() && Initial->Type == EJson::Number)
    {
        // An index, checked whole and in range before it becomes one.
        if (!McpAudioNumbers::ReadWhole(Payload, TEXT("initialState"), 0, Score.States.Num() - 1, Score.Initial, OutError))
        {
            return false;
        }
    }
    else if (Initial.IsValid() && !Initial->IsNull())
    {
        const FString Name = Initial->Type == EJson::String ? Initial->AsString() : FString();
        Score.Initial = Initial->Type == EJson::String
            ? Score.States.IndexOfByPredicate([&Name](const McpMusicScore::FState& Each) { return Each.Name.Equals(Name, ESearchCase::IgnoreCase); })
            : INDEX_NONE;
        if (!Score.States.IsValidIndex(Score.Initial))
        {
            OutError = TEXT("initialState names no state: give a state's name or its index.");
            return false;
        }
    }
    return true;
}

bool ReadState(const TSharedPtr<FJsonObject>& Payload, const McpMusicCheck::FWritten& Written, int32& OutState, FString& OutError)
{
    double Number = 0.0;
    const int32 Count = McpMusicCheck::StateCount(Written);
    if (!Payload->TryGetNumberField(TEXT("state"), Number))
    {
        OutError = TEXT("state (the index of one of the score's states) is required.");
        return false;
    }
    if (Count == 0 || Number < 0.0 || Number >= Count || Number != FMath::FloorToDouble(Number))
    {
        OutError = Count == 0 ? FString(TEXT("The score has no gain table that State selects: it has no state to change to."))
                              : FString::Printf(TEXT("state %g is not one of the score's %d states: give its index, a whole number from 0 to %d."), Number, Count, Count - 1);
        return false;
    }
    OutState = int32(Number);
    return true;
}
} // namespace McpMusicSteps
