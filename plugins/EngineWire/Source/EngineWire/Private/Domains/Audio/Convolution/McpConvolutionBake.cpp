// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_SUBMIX_CONVOLUTION_REVERB

#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Outputs/McpAudioOutputs.h"
#include "Domains/Audio/Convolution/McpConvolutionJudge.h"
#include "Domains/Audio/Convolution/McpConvolutionSynth.h"
#include "Domains/Audio/Convolution/McpConvolutionWrite.h"
#include "Domains/Audio/McpAudioPrivate.h"

#include "AudioDeviceManager.h"
#include "EffectConvolutionReverb.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Sound/SoundSubmix.h"
#include "SubmixEffects/SubmixEffectConvolutionReverb.h"
#include "Core/Compatibility/McpCompiledFeatures.h"

// bake_impulse_response and audit_impulse_response write and play the convolution reverb: a build without its
// effect classes reads them unavailable (their records' availability.compiled).
MCP_COMPILED_FEATURE(CONVOLUTION_REVERB)

namespace McpAudioHandlers
{
namespace
{
const FName ConvolutionTag(TEXT("EngineWireConvolution"));

FString BakeTag(const FString& Prefix) { return FString::Printf(TEXT("EngineWireConvolution:%s"), *Prefix); }
} // namespace

bool HandleConvolutionActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload,
                              TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const bool bBake = Lower == TEXT("bake_impulse_response");
    if (!bBake && Lower != TEXT("audit_impulse_response"))
    {
        return false;
    }
    UWorld* World = McpAudioOwnLevelOrReply(Self, Socket, RequestId);
    if (!World)
    {
        return true;
    }
    McpAcousticAnalysis::FOptions Options;
    Options.Prefix = TEXT("Convolution");
    FString Error, Code = TEXT("INVALID_ARGUMENT");
    if (!McpAcousticAnalysis::ReadOptions(Payload, Options, Error))
    {
        Self->SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    Options.bFitPlate = false;
    McpAcousticAnalysis::FResult Result;
    if (!McpAcousticAnalysis::Analyze(World, Options, Result, Error, Code))
    {
        Self->SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    TArray<TSharedPtr<FJsonValue>> Placed, ImpulsePaths, Submixes;
    if (bBake)
    {
        const FString Folder = McpAudioOutputs::FolderFor(Payload, TEXT("/Game/Audio/Acoustics"), *World);
        const TArray<FName> Tags = {ConvolutionTag, FName(*BakeTag(Options.Prefix))};
        McpAudioOutputs::FOutputs Outputs(McpAudioOutputs::OwnerOf(BakeTag(Options.Prefix), *World));
        // Everything is checked before anything changes: the volumes a rerun replaces, each room's three outputs, a
        // priority for each volume, and the audio device the engine's convolution is played on.
        TArray<AActor*> Old;
        if (!McpAcousticPlace::OwnTagged(World, AAudioVolume::StaticClass(), Tags[1], Old, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("PATH_NOT_PERMITTED"));
            return true;
        }
        TArray<const McpAcousticAnalysis::FRoomResult*> Baked;
        TArray<FString> Untraced;
        for (const McpAcousticAnalysis::FRoomResult& Room : Result.Rooms)
        {
            if (!Room.bOutdoors && Room.Responses.Num() > 0)
            {
                Baked.Add(&Room);
            }
            else if (!Room.bOutdoors)
            {
                Untraced.Add(FString::Printf(TEXT("room %d is too small for a receiver a metre from its source"), Room.Index));
            }
        }
        // A rerun replaces every volume of the prefix: one that would leave an indoor room without its reverb keeps them.
        if (Old.Num() > 0 && Untraced.Num() > 0)
        {
            Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s. The %d Audio Volumes an earlier bake with prefix %s placed were kept: give a region "
                                      "and cellSize that read these rooms, or a minRoomVolume above theirs to leave them out. Nothing was changed."),
                                      *FString::Join(Untraced, TEXT("; ")), Old.Num(), *Options.Prefix), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        for (const McpAcousticAnalysis::FRoomResult* Room : Baked)
        {
            const FString Name = FString::Printf(TEXT("%s_Room%d"), *Options.Prefix, Room->Index);
            float Priority = 0.0f;
            if (!Outputs.Check(Folder, TEXT("IR_") + Name, UAudioImpulseResponse::StaticClass(), Error, Code) ||
                !Outputs.Check(Folder, TEXT("CR_") + Name, USubmixEffectConvolutionReverbPreset::StaticClass(), Error, Code) ||
                !Outputs.Check(Folder, TEXT("SM_") + Name, USoundSubmix::StaticClass(), Error, Code))
            {
                Self->SendAutomationError(Socket, RequestId, Error, Code);
                return true;
            }
            for (const FBox& Box : Room->Boxes)
            {
                if (!McpAcousticPlace::PriorityFor(World, Result, Box, Tags, Priority, Error))
                {
                    Self->SendAutomationError(Socket, RequestId, Error, TEXT("SPAWN_FAILED"));
                    return true;
                }
            }
        }
        if (Baked.Num() > 0 && !McpConvolutionPlay::HasDevice(Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error + TEXT(" Nothing was changed."), TEXT("BAKE_FAILED"));
            return true;
        }
        // Every room's impulse response synthesized and levelled through the engine's convolution first, on transient
        // assets: nothing that exists changes until each room has played.
        TArray<McpConvolutionSynth::FImpulse> Impulses;
        TArray<double> Gains;
        for (const McpAcousticAnalysis::FRoomResult* Room : Baked)
        {
            McpConvolutionSynth::FSettings Synth;
            Synth.VolumeM3 = Room->VolumeM3;
            Synth.MaxSeconds = FMath::Clamp(1.2 * Room->Iso.T30.Max() + 0.2, 0.5, Options.Trace.MaxSeconds);
            Impulses.Add(McpConvolutionSynth::Synthesize(Room->Responses[0], Room->Responses, Synth));
            double Gain = 1.0;
            if (!McpConvolutionWrite::Level(Impulses.Last(), McpConvolutionPlay::MeasureTraced(Room->Responses).LevelDb, Gain, Error))
            {
                Self->SendAutomationError(Socket, RequestId, Error + TEXT(" Nothing was changed."), TEXT("BAKE_FAILED"));
                return true;
            }
            Gains.Add(Gain);
        }
        // Then each room's impulse response, preset and submix written and saved in that order before the level
        // changes; a later failure puts each back as it was.
        TArray<USoundSubmix*> Sends;
        TArray<USubmixEffectConvolutionReverbPreset*> Presets;
        for (int32 R = 0; R < Baked.Num(); ++R)
        {
            const FString Name = FString::Printf(TEXT("%s_Room%d"), *Options.Prefix, Baked[R]->Index);
            UAudioImpulseResponse* Ir = Outputs.Take<UAudioImpulseResponse>(Folder, TEXT("IR_") + Name, Error, Code);
            USubmixEffectConvolutionReverbPreset* Preset = Ir ? Outputs.Take<USubmixEffectConvolutionReverbPreset>(Folder, TEXT("CR_") + Name, Error, Code) : nullptr;
            USoundSubmix* Submix = Preset ? Outputs.Take<USoundSubmix>(Folder, TEXT("SM_") + Name, Error, Code) : nullptr;
            if (!Submix)
            {
                Self->SendAutomationError(Socket, RequestId, Error + Outputs.Restore() + TEXT(" The level's volumes were not changed."), Code);
                return true;
            }
            McpConvolutionWrite::Write(Impulses[R], Gains[R], *Ir, *Preset, *Submix);
            Sends.Add(Submix);
            Presets.Add(Preset);
            ImpulsePaths.Add(MakeShared<FJsonValueString>(Ir->GetPathName()));
            Submixes.Add(MakeShared<FJsonValueString>(Submix->GetPathName()));
        }
        if (!Outputs.Save(Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error + Outputs.Restore() + TEXT(" The level's volumes were not changed."), TEXT("SAVE_FAILED"));
            return true;
        }
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Bake Impulse Responses")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        McpAcousticPlace::FReplacement Replacement(World, Old);
        for (int32 R = 0; R < Baked.Num(); ++R)
        {
            const McpAcousticAnalysis::FRoomResult& Room = *Baked[R];
            for (int32 B = 0; B < Room.Boxes.Num(); ++B)
            {
                AAudioVolume* Volume = McpAcousticPlace::PlaceVolume(World, Result, Room, Room.Boxes[B], McpAcousticPlace::BoxLabel(Options.Prefix, Room, B), Tags, Error);
                if (!Volume)
                {
                    const FString Level = Replacement.Discard(TEXT("volumes")); // the new volumes go before the submixes they send to are put back
                    Self->SendAutomationError(Socket, RequestId, Error + Outputs.Restore() + Level, TEXT("SPAWN_FAILED"));
                    return true;
                }
                Replacement.Add(Volume);
                McpConvolutionWrite::SendTo(*Volume, Sends[R]);
                Placed.Add(MakeShared<FJsonValueString>(Volume->GetActorLabel()));
            }
        }
        Replacement.Commit(Resp);
        Outputs.Keep();
        // The running audio device takes the presets and submixes only once the bake stands.
        FAudioDeviceManager* Devices = GEngine ? GEngine->GetAudioDeviceManager() : nullptr;
        for (int32 R = 0; R < Sends.Num(); ++R)
        {
            McpConvolutionWrite::Apply(*Presets[R]);
            if (Devices)
            {
                Devices->RegisterSoundSubmix(Sends[R]);
            }
        }
        McpAcousticPlace::DescribeUndo(Transaction, Outputs.Assets(), Resp); // the step holds the volumes; the assets saved before it stay
        Resp->SetArrayField(TEXT("volumes"), Placed);
        Resp->SetArrayField(TEXT("impulseResponses"), ImpulsePaths);
        Resp->SetArrayField(TEXT("submixes"), Submixes);
    }
    else
    {
        McpHandlerUtils::MarkNoAssetsChanged(Resp);
    }
    const McpConvolutionJudge::FVerdict Verdict = McpConvolutionJudge::Judge(World, Result);
    TArray<TSharedPtr<FJsonValue>> Rooms;
    int32 Indoor = 0;
    for (const McpAcousticAnalysis::FRoomResult& Room : Result.Rooms)
    {
        TSharedPtr<FJsonObject> One = MakeShared<FJsonObject>();
        One->SetNumberField(TEXT("room"), Room.Index);
        One->SetNumberField(TEXT("volumeM3"), McpRoundTo(Room.VolumeM3, 10.0));
        One->SetBoolField(TEXT("outdoors"), Room.bOutdoors);
        One->SetObjectField(TEXT("source"), McpHandlerUtils::VectorToJson(Room.Source));
        if (!Room.bOutdoors && Room.Responses.Num() > 0)
        {
            ++Indoor;
            One->SetObjectField(TEXT("traced"), McpConvolutionJudge::MeasureJson(McpConvolutionPlay::MeasureTraced(Room.Responses)));
        }
        if (const McpConvolutionPlay::FMeasure* Played = Verdict.Played.Find(Room.Index))
        {
            One->SetObjectField(TEXT("played"), McpConvolutionJudge::MeasureJson(*Played));
        }
        Rooms.Add(MakeShared<FJsonValueObject>(One));
    }
    Resp->SetArrayField(TEXT("rooms"), Rooms);
    Resp->SetNumberField(TEXT("seconds"), McpRoundTo(Result.Seconds, 100.0));
    TSharedPtr<FJsonObject> Proof = MakeShared<FJsonObject>();
    Proof->SetStringField(TEXT("verdict"), Verdict.Failed == 0 ? TEXT("pass") : TEXT("fail"));
    Proof->SetArrayField(TEXT("rules"), Verdict.Rules);
    Resp->SetObjectField(bBake ? TEXT("proof") : TEXT("audit"), Proof);
    const FString Message = bBake
        ? FString::Printf(TEXT("%d rooms read (%d indoors); %d impulse responses baked and played through the engine's convolution reverb from %d Audio Volumes; proof %s (%d rules missed)."),
                          Result.Rooms.Num(), Indoor, ImpulsePaths.Num(), Placed.Num(), Verdict.Failed == 0 ? TEXT("pass") : TEXT("fail"), Verdict.Failed)
        : FString::Printf(TEXT("%d rooms read (%d indoors); audit %s: %d rules missed."), Result.Rooms.Num(), Indoor, Verdict.Failed == 0 ? TEXT("pass") : TEXT("fail"), Verdict.Failed);
    Resp->SetStringField(TEXT("message"), Message);
    Self->SendAutomationResponse(Socket, RequestId, true, Message, Resp);
    return true;
}
} // namespace McpAudioHandlers

#else
#include "Domains/Audio/McpAudioPrivate.h"

namespace McpAudioHandlers
{
// The convolution reverb's effect classes are public in the Synthesis plugin of UE 5.1 and later; a build without
// them reads the actions unavailable (their records' availability.compiled) and is answered here.
bool HandleConvolutionActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload,
                              TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    if (Lower != TEXT("bake_impulse_response") && Lower != TEXT("audit_impulse_response"))
    {
        return false;
    }
    Self->SendAutomationError(Socket, RequestId,
        FString::Printf(TEXT("%s needs the convolution reverb of UE 5.1 or later; this build has none. Nothing was done."), *Lower),
        TEXT("NOT_SUPPORTED_IN_VERSION"));
    return true;
}
} // namespace McpAudioHandlers
#endif
