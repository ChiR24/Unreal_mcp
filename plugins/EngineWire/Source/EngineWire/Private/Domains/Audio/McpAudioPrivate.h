#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Async/Async.h"
#include "AudioDevice.h"
#include "Components/AudioComponent.h"
#include "Components/SceneComponent.h"
#include "Factories/SoundAttenuationFactory.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/AmbientSound.h"
#include "Sound/AudioVolume.h"
#include "Sound/ReverbEffect.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundConcurrency.h"
#include "Sound/SoundCue.h"
#include "Sound/SoundMix.h"
#include "Sound/SoundWave.h"
#include "UObject/UObjectHash.h"

DECLARE_LOG_CATEGORY_EXTERN(LogMcpAudioHandlers, Log, All);

namespace McpAudioHandlers
{
bool BuildSanitizedAssetPath(
    const FString& InDirectory,
    const FString& AssetName,
    FString& OutDirectory,
    FString& OutFullPath,
    FString& OutError);
AActor* FindAudioActorByName(const FString& ActorName, UWorld* World);
USceneComponent* EnsureAudioAttachRoot(AActor* Actor);
UAudioComponent* CreateRegisteredAudioComponent(
    AActor* Owner,
    USoundBase* Sound,
    const FVector& Location,
    const FRotator& Rotation);
UAudioComponent* CreateAudioComponentAtEditorLocation(
    UWorld* World,
    USoundBase* Sound,
    const FVector& Location,
    const FRotator& Rotation,
    const FString& ActorName);
// componentName (a rename when free), volume and pitch, each only when sent.
void ApplyAudioComponentOptions(UAudioComponent* AudioComp, const TSharedPtr<FJsonObject>& Payload);
// attenuationPath and concurrencyPath, each optional; false with OutError when one is sent and does not load.
bool LoadOptionalAudioSettings(const TSharedPtr<FJsonObject>& Payload, USoundAttenuation*& OutAttenuation, USoundConcurrency*& OutConcurrency, FString& OutError);
// The 2D sounds play_sound started; stop_sound, pause_sound and resume_sound act on them.
TArray<TWeakObjectPtr<UAudioComponent>>& McpPreviewSounds();
// A sound, mix or class by path (any content mount) or by bare asset name under /Game; null when none is found.
USoundBase* ResolveSoundAsset(const FString& SoundPath);
USoundMix* ResolveSoundMix(const FString& MixPath);
USoundClass* ResolveSoundClass(const FString& ClassPath);
// The payload's soundPath through ResolveSoundAsset; null after the reply (INVALID_ARGUMENT when it is missing,
// ASSET_NOT_FOUND when nothing resolves).
USoundBase* LoadSoundOrReply(UEngineWireSubsystem* Self, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
                             const FString& RequestId, const TSharedPtr<FJsonObject>& Payload);
// The editor world a handler spawns into; null after the reply (NO_EDITOR without an editor, NO_WORLD without a world).
UWorld* McpAudioEditorWorldOrReply(UEngineWireSubsystem* Self, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
                                   const FString& RequestId);
// McpAudioEditorWorldOrReply for a handler that reads the open level or places its own actors in it: also null after
// a PATH_NOT_PERMITTED reply when any level of the world is outside a path-restricted caller's paths (the open level,
// the current level new actors go to, or a loaded sublevel, whose actors and collision the handler's queries reach).
UWorld* McpAudioOwnLevelOrReply(UEngineWireSubsystem* Self, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket, const FString& RequestId);
// Work that answers RequestId after its handler returned (an offline render ended, McpMetaSoundRender): run in the
// request's brackets (UEngineWireSubsystem::RunLatentReply), so the reply carries what a direct one does; nothing runs
// when the subsystem is gone. Action names the call as the journal does ("manage_audio <action>").
void McpAudioLatentReply(const TWeakObjectPtr<UEngineWireSubsystem>& Self, const FString& RequestId, const FString& Action, TFunction<void(UEngineWireSubsystem&)> Work);
// Work(*Run) on a pool thread, then Then(Run) on the game thread. The worker hands its hold on Run on to the game-thread
// step, so whatever Run holds (strong holds on sounds and waves among it) is let go on the game thread, whichever of
// the two ends last. Work takes the run by reference and keeps nothing of it. A TSharedRef cannot be moved from (its
// move copies), so the hold travels as a TSharedPtr.
template <typename TRun, typename FWork, typename FThen>
TFuture<void> McpAudioOnWorkerThenGame(const TSharedRef<TRun, ESPMode::ThreadSafe>& Run, FWork&& Work, FThen&& Then)
{
    return Async(EAsyncExecution::ThreadPool, [Held = TSharedPtr<TRun, ESPMode::ThreadSafe>(Run), Work = Forward<FWork>(Work), Then = Forward<FThen>(Then)]() mutable
    {
        Work(*Held);
        AsyncTask(ENamedThreads::GameThread, [Held = MoveTemp(Held), Then = MoveTemp(Then)]() mutable { Then(Held.ToSharedRef()); });
    });
}
// A 2D sound's component, not playing yet; it destroys itself when it ends. In the editor it belongs to no world: the engine
// hangs one with a world on the level's WorldSettings, and making it, and its end, read as changes of the open level (the
// journal named a measured sound as the last change, and the end of the sound as the user's).
UAudioComponent* McpCreateSound2D(UWorld* World, USoundBase* Sound, float Volume, float Pitch, float StartTime);
// The world whose sound is heard: a running game's while one plays (its audio device is the active one and the
// editor world's is muted), else the editor's.
inline UWorld* McpAudibleWorld()
{
    return McpHandlerUtils::GetPlayOrEditorWorld();
}

using FAudioActionHandler = bool (*)(
    UEngineWireSubsystem* Self,
    const FString& RequestId,
    const FString& Lower,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);

bool HandlePlaybackActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
// play_sound_measure: plays a sound and answers, once it ends, with the level the mixer metered for it.
bool HandleMeasureActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
bool HandlePauseActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
bool HandleAmbientActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
bool HandleMixActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
bool HandleComponentActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
bool HandleSpatialActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
bool HandleFadeAndReverbActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
// analyze_acoustics: a room's size and reverberation time from rays cast where a listener stands (McpAcoustics).
bool HandleAcousticsActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
// compile_acoustics and audit_acoustics: a region read as rooms, each traced in octave bands and given an Audio Volume
// whose reverb is fitted to the engine's own reverb (Acoustics/).
bool HandleAcousticCompileActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
// bake_impulse_response and audit_impulse_response: each room's impulse response synthesized from its tracing, written
// as a Convolution Reverb on a submix its Audio Volumes send to, and judged played through the engine's convolution.
bool HandleConvolutionActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
// compile_impact_sound and audit_impact_sound: a struck mesh's vibration modes (finite elements on its voxels) as a
// MetaSound bank of band passes, judged from the MetaSound played offline through the engine (Modal/).
bool HandleModalActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
// analyze_music, compile_adaptive_music, audit_adaptive_music, play_adaptive_music and set_music_state: stems and states
// as a looping MetaSound whose state changes land on the bar, model checked, played offline, and run on a Quartz clock (Music/).
bool HandleMusicActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
// compile_soundscape and audit_soundscape: ambience placed by CP-SAT over listeners on the level's floors, as the
// engine hears it (attenuation, occlusion, Audio Volumes), under a voice budget (Soundscape/).
bool HandleSoundscapeActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
// compile_sweeteners, audit_sweeteners, play_sweeteners: a soundscape's one-shots as a seeded Bernoulli process on a
// clock, replayed exactly and proven by renders at each emitter's seed, played on a Quartz clock (Soundscape/).
bool HandleSweetenerActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
/** play_sweeteners: the prefix's emitters started on the next beat of a Quartz clock (the named one when it runs). */
void PlaySweeteners(UEngineWireSubsystem* Self, const FString& RequestId, UWorld* World, const TSharedPtr<FJsonObject>& Payload, const FString& Prefix, double PeriodS,
                    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
}
