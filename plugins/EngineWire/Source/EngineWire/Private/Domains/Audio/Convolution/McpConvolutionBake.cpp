// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Convolution/McpConvolutionJudge.h"
#include "Domains/Audio/Convolution/McpConvolutionSynth.h"
#include "Domains/Audio/McpAudioPrivate.h"

#include "AudioDeviceManager.h"
#include "EffectConvolutionReverb.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Sound/SoundSubmix.h"
#include "SubmixEffects/SubmixEffectConvolutionReverb.h"

namespace McpAudioHandlers
{
namespace
{
const FName ConvolutionTag(TEXT("EngineWireConvolution"));

FString BakeTag(const FString& Prefix) { return FString::Printf(TEXT("EngineWireConvolution:%s"), *Prefix); }

// The room's impulse response written into its asset: stereo, one ear a channel, played mono-in true-stereo out (an
// omnidirectional source heard by two ears), its level set so the engine's convolution plays the room's level.
bool WriteImpulse(UAudioImpulseResponse& Ir, USubmixEffectConvolutionReverbPreset& Preset, const McpConvolutionSynth::FImpulse& Impulse, double WantedDb,
                  double& OutPlayedDb, FString& OutError)
{
    Ir.NumChannels = 2;
    Ir.SampleRate = int32(Impulse.SampleRate);
    Ir.bTrueStereo = true;
    Ir.NormalizationVolumeDb = 0.0f;
    double Gain = 1.0;
    for (int32 Pass = 0; Pass < 2; ++Pass)
    {
        Ir.ImpulseResponse.SetNumUninitialized(2 * Impulse.Left.Num());
        for (int32 I = 0; I < Impulse.Left.Num(); ++I)
        {
            Ir.ImpulseResponse[2 * I] = float(Gain * Impulse.Left[I]);
            Ir.ImpulseResponse[2 * I + 1] = float(Gain * Impulse.Right[I]);
        }
        FSubmixEffectConvolutionReverbSettings Settings = Preset.Settings;
        Settings.NormalizationVolumeDb = 0.0f;
        Settings.WetVolumeDb = 0.0f;
        Settings.DryVolumeDb = -96.0f; // the submix hears only its sends: no second copy of the dry sound
        Settings.bMixInputChannelFormatToImpulseResponseFormat = true;
        Settings.bMixReverbOutputToOutputChannelFormat = true;
        Preset.SetSettings(Settings);
        Preset.SetImpulseResponse(&Ir);
        TArray<float> Left, Right;
        double SampleRate = 0.0;
        if (!McpConvolutionPlay::Play(Preset, Left, Right, SampleRate, OutError))
        {
            return false;
        }
        // The engine's convolution measured, its gain corrected to the room's (it scales exactly as the samples do).
        OutPlayedDb = McpConvolutionPlay::Measure(Left, Right, SampleRate).LevelDb;
        Gain *= FMath::Pow(10.0, (WantedDb - OutPlayedDb) / 20.0);
    }
    Ir.MarkPackageDirty();
    Preset.MarkPackageDirty();
    return true;
}

void SendTo(AAudioVolume& Volume, USoundSubmix* Submix)
{
    FReverbSettings Reverb = Volume.GetReverbSettings();
    Reverb.bApplyReverb = false; // the convolution is the room's reverb: no plate over it
    Volume.SetReverbSettings(Reverb);
    FSoundSubmixSendInfo Send;
    Send.SoundSubmix = Submix;
    Send.SendLevelControlMethod = ESendLevelControlMethod::Manual;
    Send.SendLevel = 1.0f;
#if MCP_HAS_SUBMIX_SEND_STAGE
    Send.SendStage = ESubmixSendStage::PreDistanceAttenuation; // a room's reverberant level stays as the source moves off
#endif
    FAudioVolumeSubmixSendSettings Settings;
    Settings.ListenerLocationState = EAudioVolumeLocationState::InsideTheVolume;
    Settings.SubmixSends.Add(Send);
    Volume.SetSubmixSendSettings({Settings});
}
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
    TArray<TSharedPtr<FJsonValue>> Placed, Impulses, Submixes;
    if (bBake)
    {
        FString Folder = TEXT("/Game/Audio/Acoustics");
        Payload->TryGetStringField(TEXT("folder"), Folder);
        // Everything is checked before anything changes: the volumes a rerun replaces, each room's three outputs, and the
        // audio device the engine's convolution is played on.
        TArray<AActor*> Old;
        if (!McpAcousticPlace::OwnTagged(World, AAudioVolume::StaticClass(), FName(*BakeTag(Options.Prefix)), Old, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("PATH_NOT_PERMITTED"));
            return true;
        }
        TArray<const McpAcousticAnalysis::FRoomResult*> Baked;
        for (const McpAcousticAnalysis::FRoomResult& Room : Result.Rooms)
        {
            if (!Room.bOutdoors && Room.Responses.Num() > 0)
            {
                Baked.Add(&Room);
            }
        }
        for (const McpAcousticAnalysis::FRoomResult* Room : Baked)
        {
            const FString Name = FString::Printf(TEXT("%s_Room%d"), *Options.Prefix, Room->Index);
            if (!McpAcousticPlace::CheckOutput<UAudioImpulseResponse>(Folder, TEXT("IR_") + Name, Error, Code) ||
                !McpAcousticPlace::CheckOutput<USubmixEffectConvolutionReverbPreset>(Folder, TEXT("CR_") + Name, Error, Code) ||
                !McpAcousticPlace::CheckOutput<USoundSubmix>(Folder, TEXT("SM_") + Name, Error, Code))
            {
                Self->SendAutomationError(Socket, RequestId, Error, Code);
                return true;
            }
        }
        if (Baked.Num() > 0 && !McpConvolutionPlay::HasDevice(Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error + TEXT(" Nothing was changed."), TEXT("BAKE_FAILED"));
            return true;
        }
        // Each room's impulse response, preset and submix are written, then saved in that order, before the level
        // changes, so a failure leaves its volumes as they were.
        TArray<USoundSubmix*> Sends;
        TArray<UObject*> Outputs;
        for (const McpAcousticAnalysis::FRoomResult* Room : Baked)
        {
            McpConvolutionSynth::FSettings Synth;
            Synth.VolumeM3 = Room->VolumeM3;
            Synth.MaxSeconds = FMath::Clamp(1.2 * Room->Iso.T30.Max() + 0.2, 0.5, Options.Trace.MaxSeconds);
            const McpConvolutionSynth::FImpulse Impulse = McpConvolutionSynth::Synthesize(Room->Responses[0], Room->Responses, Synth);
            const FString Name = FString::Printf(TEXT("%s_Room%d"), *Options.Prefix, Room->Index);
            UAudioImpulseResponse* Ir = McpAcousticPlace::FindOrCreate<UAudioImpulseResponse>(Folder, TEXT("IR_") + Name, Error, Code);
            USubmixEffectConvolutionReverbPreset* Preset = Ir ? McpAcousticPlace::FindOrCreate<USubmixEffectConvolutionReverbPreset>(Folder, TEXT("CR_") + Name, Error, Code) : nullptr;
            USoundSubmix* Submix = Preset ? McpAcousticPlace::FindOrCreate<USoundSubmix>(Folder, TEXT("SM_") + Name, Error, Code) : nullptr;
            double PlayedDb = 0.0;
            if (!Submix || !WriteImpulse(*Ir, *Preset, Impulse, McpConvolutionPlay::MeasureTraced(Room->Responses).LevelDb, PlayedDb, Error))
            {
                Self->SendAutomationError(Socket, RequestId, Error + TEXT(" Nothing was saved, and the level's volumes were not changed."),
                                          Code == TEXT("INVALID_ARGUMENT") ? FString(TEXT("BAKE_FAILED")) : Code);
                return true;
            }
            Submix->SubmixEffectChain.Reset();
            Submix->SubmixEffectChain.Add(Preset);
            Submix->MarkPackageDirty();
            if (FAudioDeviceManager* Devices = GEngine ? GEngine->GetAudioDeviceManager() : nullptr)
            {
                Devices->RegisterSoundSubmix(Submix);
            }
            Outputs.Append({Ir, Preset, Submix});
            Sends.Add(Submix);
            Impulses.Add(MakeShared<FJsonValueString>(Ir->GetPathName()));
            Submixes.Add(MakeShared<FJsonValueString>(Submix->GetPathName()));
        }
        if (!McpAcousticPlace::SaveAll(Outputs, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error + TEXT(" The level's volumes were not changed."), TEXT("SAVE_FAILED"));
            return true;
        }
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Bake Impulse Responses")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        McpAcousticPlace::FReplacement Replacement(World, Old);
        for (int32 R = 0; R < Baked.Num(); ++R)
        {
            const McpAcousticAnalysis::FRoomResult& Room = *Baked[R];
            for (int32 B = 0; B < Room.Boxes.Num(); ++B)
            {
                if (AAudioVolume* Volume = McpAcousticPlace::PlaceVolume(World, Result, Room, Room.Boxes[B], McpAcousticPlace::BoxLabel(Options.Prefix, Room, B),
                                                                         {ConvolutionTag, FName(*BakeTag(Options.Prefix))}))
                {
                    Replacement.Add(Volume);
                    SendTo(*Volume, Sends[R]);
                    Placed.Add(MakeShared<FJsonValueString>(Volume->GetActorLabel()));
                }
            }
        }
        Resp->SetNumberField(TEXT("removed"), Replacement.Commit());
        McpAcousticPlace::DescribeUndo(Transaction, Outputs, Resp); // the step holds the volumes; the assets saved before it stay
        Resp->SetArrayField(TEXT("volumes"), Placed);
        Resp->SetArrayField(TEXT("impulseResponses"), Impulses);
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
                          Result.Rooms.Num(), Indoor, Impulses.Num(), Placed.Num(), Verdict.Failed == 0 ? TEXT("pass") : TEXT("fail"), Verdict.Failed)
        : FString::Printf(TEXT("%d rooms read (%d indoors); audit %s: %d rules missed."), Result.Rooms.Num(), Indoor, Verdict.Failed == 0 ? TEXT("pass") : TEXT("fail"), Verdict.Failed);
    Resp->SetStringField(TEXT("message"), Message);
    Self->SendAutomationResponse(Socket, RequestId, true, Message, Resp);
    return true;
}
} // namespace McpAudioHandlers
