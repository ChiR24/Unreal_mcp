// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/McpMusicSteps.h"

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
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
        OutError = FString::Printf(TEXT("%s is outside this caller's paths. Nothing was read or changed."), *Wave->GetPathName());
        OutCode = TEXT("PATH_NOT_PERMITTED");
        return false;
    }
    // Its length from the import, known before it is decoded; then what was decoded.
    const FString TooLong = FString::Printf(TEXT("With %s the sounds run past %.0f million sample frames in all (about 46 minutes at 48 kHz), more than one request ")
                                            TEXT("decodes: give fewer or shorter ones."), *Wave->GetPathName(), MaxHeldFrames / 1e6);
    if (HeldFrames + double(Wave->Duration) * Wave->GetImportedSampleRate() > MaxHeldFrames)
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

// The quantum: "beat", "bar" (default) or "phrase" (phraseBars bars).
bool ReadQuantum(const TSharedPtr<FJsonObject>& Payload, McpMusicScore::FScore& Score, FString& OutError)
{
    double Number = 0.0;
    if (Payload->TryGetNumberField(TEXT("beatsPerBar"), Number))
    {
        Score.BeatsPerBar = FMath::Clamp(int32(Number), 1, 16);
    }
    FString Quantum = TEXT("bar");
    Payload->TryGetStringField(TEXT("quantum"), Quantum);
    int32 PhraseBars = 4;
    if (Payload->TryGetNumberField(TEXT("phraseBars"), Number))
    {
        PhraseBars = FMath::Clamp(int32(Number), 1, 64);
    }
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
        Score.QuantumBeats = Score.BeatsPerBar * PhraseBars;
    }
    else
    {
        OutError = FString::Printf(TEXT("quantum '%s' is not beat, bar or phrase."), *Quantum);
        return false;
    }
    if (Payload->TryGetNumberField(TEXT("crossfadeBeats"), Number))
    {
        Score.FadeBeats = FMath::Max(0.0, Number);
    }
    if (Score.FadeBeats > Score.QuantumBeats)
    {
        OutError = FString::Printf(TEXT("crossfadeBeats %.2f is longer than the quantum (%d beats): a fade must end before the next change can land."), Score.FadeBeats,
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
        if (!ReadStem(Value->AsString(), HeldFrames, Stem, OutError, OutCode))
        {
            return false;
        }
        Score.Stems.Add(MoveTemp(Stem));
    }
    if (!ReadQuantum(Payload, Score, OutError))
    {
        return false;
    }
    OutBpm = 0.0;
    Payload->TryGetNumberField(TEXT("bpm"), OutBpm);
    if (OutBpm != 0.0 && (OutBpm < 30.0 || OutBpm > 300.0))
    {
        OutError = TEXT("bpm, when given, is between 30 and 300.");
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
            const double G = Gain->AsNumber();
            if (G < 0.0 || G > 4.0)
            {
                OutError = FString::Printf(TEXT("State %s has a gain %.3f outside 0..4 (linear)."), *State.Name, G);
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
    if (const TSharedPtr<FJsonValue> Initial = Payload->TryGetField(TEXT("initialState")))
    {
        if (Initial->Type == EJson::Number)
        {
            Score.Initial = int32(Initial->AsNumber());
        }
        else
        {
            Score.Initial = Score.States.IndexOfByPredicate([&](const McpMusicScore::FState& Each) { return Each.Name.Equals(Initial->AsString(), ESearchCase::IgnoreCase); });
        }
        if (!Score.States.IsValidIndex(Score.Initial))
        {
            OutError = TEXT("initialState names no state.");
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
