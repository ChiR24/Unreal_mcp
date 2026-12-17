// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"
#include "Domains/Audio/Outputs/McpAudioOutputs.h"
#include "Sound/SoundAttenuation.h"

class AActor;
class UClass;
class UWorld;
class USoundBase;
class USoundClass;
namespace McpAcousticPlace
{
class FReplacement;
}

// A level's ambience as a placement problem. Listeners stand at ear height over every floor of a region (the air
// read as in compile_acoustics, so rooms and the outside are known), on the navmesh when there is one. Each layer
// (wind outside, a hum inside, water at a fountain) has candidate emitter spots and a few volumes to choose from, a
// band of levels it should be heard at in its zone and a level it should stay under elsewhere. What a listener hears
// of an emitter is what the engine gives it: the attenuation's own curve (FBaseAttenuationSettings::Evaluate), its
// cull at the attenuation's reach (a voice), its occlusion trace from the sound to the listener, and the Audio
// Volumes' interior and exterior volumes by the engine's rules (FActiveSound::HandleInteriorVolumes). Intensities
// add, so a layer's level at a listener is linear in which emitters play: the choice is a 0-1 program solved by
// CP-SAT lexicographically (coverage as each layer's share of its zone, then leakage, then fewest emitters, each phase
// holding the last one's optimum), under a voice budget at every listener.
namespace McpSoundscape
{
enum class EZone : uint8
{
    All,
    Inside,  // in a room
    Outside, // under open sky or out of the region's rooms
    Near,    // within NearCm of the layer's anchors, through the air (a wall between is the way round it)
};

struct FLayer
{
    FString Name;
    USoundBase* Sound = nullptr;
    FString AnchorMatch;      // empty: emitters may stand anywhere in the air; else on actors whose label, name, tags or class contain it
    EZone Zone = EZone::All;
    double NearCm = 1000.0;
    double MinDb = -12.0, MaxDb = 0.0, QuietDb = -30.0; // re one emitter at volume 1 inside its inner radius
    double InnerCm = 200.0, FalloffCm = 1500.0;
    TArray<double> Volumes = {1.0, 0.71, 0.5, 0.35, 0.25};
    bool bOcclusion = true;
    double OcclusionVolume = 0.35, OcclusionLpfHz = 2000.0;
    bool bAmbientZones = true; // the Audio Volumes' interior and exterior volumes apply to it
    double Share = 0.95;       // of its zone's listeners to hold within the band
    // The sound's power spectrum (Welch, Hann), for what the engine's low-passes take of it; flat when the sound has no
    // PCM to read (a MetaSound or a cue).
    TSharedPtr<const TArray<double>> Spectrum;
    double SpectrumRate = 48000.0;
};

struct FOptions
{
    McpAcousticAnalysis::FOptions Region;
    TArray<FLayer> Layers;
    int32 VoiceBudget = 6;
    double ListenerHeightCm = 170.0, ListenerSpacingCm = 200.0;
    double CandidateSpacingCm = 400.0, EmitterHeightCm = 250.0;
    double Seconds = 20.0;
    FString Prefix = TEXT("Soundscape");
};

struct FListener
{
    FVector At = FVector::ZeroVector;
    bool bOutside = false;
    int32 Room = INDEX_NONE;
    int32 Cell = INDEX_NONE; // its air cell
};

/** A playing emitter as the engine sees it. */
struct FVoice
{
    int32 Layer = INDEX_NONE;
    FVector At = FVector::ZeroVector;
    FSoundAttenuationSettings Settings;
    double Volume = 1.0;
    bool bInterior = false; // the Audio Volumes apply
    const AActor* Owner = nullptr;
    TSharedPtr<const TArray<double>> Spectrum; // its layer's
    double SpectrumRate = 48000.0;
};

/** The share of a sound's power the mixer's one-pole low-pass at CutoffHz lets through (Audio::FInterpolatedLPF): none at a
 *  cutoff of zero or below, all at MAX_FILTER_FREQUENCY and above (the mixer bypasses the filter). MixerRate > 0. */
double LowPassShare(const TArray<double>* Spectrum, double SpectrumRate, double CutoffHz, double MixerRate = 48000.0);

struct FSite
{
    TArray<FListener> Listeners;
    TArray<TArray<bool>> InZone;      // per layer, per listener
    TArray<TArray<FVector>> Anchors;  // per layer: the anchor actors' bounds centres
    TArray<TArray<FBox>> AnchorBoxes; // per layer
    TArray<TArray<float>> Near;       // per layer with zone near: per air cell, cm through the air from its anchors
    McpAcousticAnalysis::FResult Air;
    TArray<bool> OpenRooms;           // per room: its air touches the outside air on the region's edge (OpenRooms)
    bool bNavmesh = false;
};

struct FPlacement
{
    TArray<FVoice> Voices;
    FString Status;   // optimal when every phase is
    FString Phases;   // each phase's status, value and bound
    double Objective = 0.0, Bound = 0.0, WallSeconds = 0.0;
    int32 Candidates = 0, Variables = 0, Constraints = 0;
    TArray<int32> PredictedCovered; // per layer, by the program
};

struct FLayerHeard
{
    int32 ZoneListeners = 0, Covered = 0, Leaking = 0, Emitters = 0;
    double WorstDb = 0.0; // farthest outside the band, dB
    FVector WorstAt = FVector::ZeroVector;
    double MedianDb = -200.0;
    double LoudestLeakDb = -200.0; // outside its zone
};

struct FHeard
{
    TArray<FLayerHeard> Layers;
    TArray<TArray<double>> LevelDb; // per layer, per listener
    TArray<int32> Voices;           // per listener
    int32 MaxVoices = 0;
    FVector MaxVoicesAt = FVector::ZeroVector;
};

/** Field of Object when it is sent: a finite number from Min to Max (a whole one when bWhole), into InOut; false with
 *  OutError (Where before the field's name) when it is anything else. InOut keeps its default when the field is absent. */
bool ReadNumber(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, double Min, double Max, bool bWhole, double& InOut, FString& OutError,
                const FString& Where = FString());

/** The open map as one folder name (its package path), so the default outputs of two maps do not meet. */
FString MapFolder(const UWorld& World);

/** What uses any of Assets besides the actors of World carrying Tag (the compile's own emitters): the packages that
 *  reference one (another asset, another map, an actor of World whose cell or data layer is not loaded, whose tags
 *  cannot be read) and the other actors of World that do; empty when nothing else does. */
TArray<FString> OtherUsers(UWorld& World, const TArray<UObject*>& Assets, const FName& Tag);

/** Reads the layers and options, each number refused (INVALID_ARGUMENT) outside its range; Sound is loaded by path
 *  (PATH_NOT_PERMITTED in OutCode when it is outside a path-restricted caller's paths; OutCode is left as it was for any
 *  other refusal). */
bool ReadOptions(const TSharedPtr<FJsonObject>& Payload, FOptions& Out, FString& OutError, FString& OutCode);

/** The attenuation the layer's emitters use. */
FSoundAttenuationSettings Attenuation(const FLayer& Layer);

/** The region's air, its listeners and each layer's zone and anchors. */
bool Survey(UWorld* World, const FOptions& Options, FSite& Out, FString& OutError, FString& OutCode);

/** An emitter's amplitude at a listener by the engine's rules; false when out of its reach (no voice). */
bool Gain(UWorld* World, const FVoice& Voice, const FVector& Listener, double& OutGain);

/** A placement under way: the candidate spots and their CP-SAT program. */
struct FPlanned;

/** Candidates, their gains at every listener (traced in World, on the game thread), and the CP-SAT program, into Out;
 *  SOLVER_UNAVAILABLE in a build without CP-SAT. */
bool Plan(UWorld* World, const FOptions& Options, const FSite& Site, TSharedPtr<FPlanned, ESPMode::ThreadSafe>& Out, FString& OutError, FString& OutCode);

/** The program solved phase by phase within Options.Seconds, the placement into Out (TIMEOUT or NO_PLACEMENT when none
 *  is found): reads only the numbers of Options, Site and Planned (no object, no world), so it runs off the game thread. */
bool Solve(const FOptions& Options, const FSite& Site, FPlanned& Planned, FPlacement& Out, FString& OutError, FString& OutCode);

/** What every listener hears of the voices. */
FHeard Hear(UWorld* World, const FOptions& Options, const FSite& Site, const TArray<FVoice>& Voices);

/** The rules on what is heard: coverage and leakage per layer, the voice budget. */
TSharedPtr<FJsonObject> Judge(const FOptions& Options, const FHeard& Heard, int32& OutFailed);

/** The tag every emitter of the soundscape with this prefix carries. */
FName SceneTag(const FString& Prefix);

/** The level's emitters of this soundscape as the engine will play them; one that plays no layer's sound, a sound other
 *  than its layer's, or does not start on its own (Auto Activate off), is a note instead of a voice. */
TArray<FVoice> ReadVoices(UWorld* World, const FOptions& Options, TArray<FString>& OutNotes);

/** Each layer's attenuation under Folder, and its sound class where the sound's own disagrees with whether the Audio
 *  Volumes apply, owned by Owner (McpAudioOutputs: this prefix's soundscape in this map). A recompile writes into the
 *  assets an earlier one left, which that compile's emitters play through until the new ones stand, so the whole state
 *  of each is kept until the call ends (Keep), and put back otherwise. */
class FLayerAssets
{
public:
    explicit FLayerAssets(const FString& Owner) : Outputs(Owner) {}

    /** Every output checked (McpAudioOutputs::FOutputs::Check: another owner's or a hand-made asset there is
     *  ASSET_EXISTS, unsaved changes are UNSAVED_CHANGES; and one that anything but this soundscape's emitters uses is
     *  ASSET_EXISTS, naming the users), then written and saved; false with OutError and OutCode (SAVE_FAILED when one
     *  could not be saved), everything put back (PutBack), before the level is touched. */
    bool Write(UWorld& World, const FOptions& Options, const FString& Folder, TArray<TSharedPtr<FJsonValue>>& OutAssets, FString& OutError, FString& OutCode);
    /** After a refusal part way: each asset an earlier compile left holds what it held again (saved again where this
     *  call saved it), and each this call made is deleted. What the reply says of it. */
    FString PutBack();
    /** The emitters stand: the assets keep what Write wrote. */
    void Keep() { Outputs.Keep(); }
    /** The assets Write wrote and saved, in the order it wrote them. */
    TArray<UObject*> Saved() const { return Outputs.Assets(); }

    TArray<USoundAttenuation*> Attenuations; // per layer
    TArray<USoundClass*> Classes;            // per layer; null where the sound's own class decides

private:
    bool Check(UWorld& World, const FName& Tag, UClass* Kind, const FString& Folder, const FString& Name, FString& OutError, FString& OutCode) const;
    McpAudioOutputs::FOutputs Outputs; // in the order the outputs are written: each layer's attenuation, then its class
};

/** The placement's voices as Ambient Sounds tagged with the prefix and their layer, each added to Replacement as it is
 *  placed; false with OutError when one cannot be spawned. */
bool Emit(UWorld* World, const FOptions& Options, const FPlacement& Placement, const TArray<USoundAttenuation*>& Attenuations, const TArray<USoundClass*>& Classes,
          McpAcousticPlace::FReplacement& Replacement, TArray<TSharedPtr<FJsonValue>>& OutPlaced, FString& OutError);
} // namespace McpSoundscape
