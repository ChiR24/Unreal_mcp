// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"
#include "Domains/Audio/Acoustics/McpAcousticJudge.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/McpAudioPrivate.h"

#include "Foundation/McpScopedEditorTransaction.h"

namespace McpAudioHandlers
{
namespace
{
const FName AcousticsTag(TEXT("EngineWireAcoustics"));

FString CompileTag(const FString& Prefix) { return FString::Printf(TEXT("EngineWireAcoustics:%s"), *Prefix); }

FString EffectName(const FString& Prefix, const McpAcousticAnalysis::FRoomResult& Room) { return FString::Printf(TEXT("RE_%s_Room%d"), *Prefix, Room.Index); }

void WriteEffect(UReverbEffect& Effect, const McpAcousticReverb::FParams& Params)
{
    Effect.DecayTime = Params.DecayTime;
    Effect.DecayHFRatio = Params.DecayHFRatio;
    Effect.AirAbsorptionGainHF = Params.AirAbsorptionGainHF;
    Effect.ReflectionsGain = Params.ReflectionsGain;
    Effect.GainHF = Params.GainHF;
    Effect.ReflectionsDelay = Params.ReflectionsDelay;
    Effect.LateDelay = Params.LateDelay;
    Effect.Gain = Params.Gain;
    Effect.LateGain = Params.LateGain;
    Effect.Density = Params.Density;
    Effect.Diffusion = Params.Diffusion;
    Effect.bBypassEarlyReflections = Params.bBypassEarlyReflections;
    Effect.bBypassLateReflections = Params.bBypassLateReflections;
    Effect.MarkPackageDirty();
}
} // namespace

bool HandleAcousticCompileActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload,
                                  TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const bool bCompile = Lower == TEXT("compile_acoustics");
    if (!bCompile && Lower != TEXT("audit_acoustics"))
    {
        return false;
    }
    UWorld* World = McpAudioOwnLevelOrReply(Self, Socket, RequestId);
    if (!World)
    {
        return true;
    }
    McpAcousticAnalysis::FOptions Options;
    FString Error, Code = TEXT("INVALID_ARGUMENT");
    if (!McpAcousticAnalysis::ReadOptions(Payload, Options, Error))
    {
        Self->SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    McpAcousticAnalysis::FResult Result;
    // An audit fits the plate reverb too: what it plays at its best tells a misplaced volume from the plate's reach.
    if (!McpAcousticAnalysis::Analyze(World, Options, Result, Error, Code))
    {
        Self->SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    TArray<TSharedPtr<FJsonValue>> Placed, Assets;
    if (bCompile)
    {
        FString Folder = TEXT("/Game/Audio/Acoustics");
        Payload->TryGetStringField(TEXT("folder"), Folder);
        // Everything is checked before anything changes: the volumes a rerun replaces, and each room's reverb effect.
        TArray<AActor*> Old;
        if (!McpAcousticPlace::OwnTagged(World, AAudioVolume::StaticClass(), FName(*CompileTag(Options.Prefix)), Old, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("PATH_NOT_PERMITTED"));
            return true;
        }
        TArray<const McpAcousticAnalysis::FRoomResult*> Compiled;
        for (const McpAcousticAnalysis::FRoomResult& Room : Result.Rooms)
        {
            if (!Room.bOutdoors && Room.bDecayRead)
            {
                Compiled.Add(&Room);
            }
        }
        for (const McpAcousticAnalysis::FRoomResult* Room : Compiled)
        {
            if (!McpAcousticPlace::CheckOutput<UReverbEffect>(Folder, EffectName(Options.Prefix, *Room), Error, Code))
            {
                Self->SendAutomationError(Socket, RequestId, Error, Code);
                return true;
            }
        }
        // The effects are written and saved before the level changes, so a failure leaves its volumes as they were.
        TArray<UReverbEffect*> Effects;
        TArray<UObject*> Outputs;
        for (const McpAcousticAnalysis::FRoomResult* Room : Compiled)
        {
            UReverbEffect* Effect = McpAcousticPlace::FindOrCreate<UReverbEffect>(Folder, EffectName(Options.Prefix, *Room), Error, Code);
            if (!Effect)
            {
                Self->SendAutomationError(Socket, RequestId, Error + TEXT(" Nothing was saved, and the level's volumes were not changed."), Code);
                return true;
            }
            WriteEffect(*Effect, Room->Reverb);
            Effects.Add(Effect);
            Outputs.Add(Effect);
            Assets.Add(MakeShared<FJsonValueString>(Effect->GetPathName()));
        }
        if (!McpAcousticPlace::SaveAll(Outputs, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error + TEXT(" The level's volumes were not changed."), TEXT("SAVE_FAILED"));
            return true;
        }
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Acoustics")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        McpAcousticPlace::FReplacement Replacement(World, Old);
        for (int32 R = 0; R < Compiled.Num(); ++R)
        {
            const McpAcousticAnalysis::FRoomResult& Room = *Compiled[R];
            for (int32 B = 0; B < Room.Boxes.Num(); ++B)
            {
                if (AAudioVolume* Volume = McpAcousticPlace::PlaceVolume(World, Result, Room, Room.Boxes[B], McpAcousticPlace::BoxLabel(Options.Prefix, Room, B),
                                                                         {AcousticsTag, FName(*CompileTag(Options.Prefix))}))
                {
                    Replacement.Add(Volume);
                    FReverbSettings Reverb;
                    Reverb.bApplyReverb = true;
                    Reverb.ReverbEffect = Effects[R];
                    Reverb.Volume = Room.Reverb.Volume;
                    Reverb.FadeTime = 0.5f;
                    Volume->SetReverbSettings(Reverb);
                    Placed.Add(MakeShared<FJsonValueString>(Volume->GetActorLabel()));
                }
            }
        }
        Resp->SetNumberField(TEXT("removed"), Replacement.Commit());
        McpAcousticPlace::DescribeUndo(Transaction, Outputs, Resp); // the step holds the volumes; the effects saved before it stay
        Resp->SetArrayField(TEXT("volumes"), Placed);
        Resp->SetArrayField(TEXT("reverbEffects"), Assets);
    }
    else
    {
        McpHandlerUtils::MarkNoAssetsChanged(Resp);
    }
    TArray<TSharedPtr<FJsonValue>> Rooms;
    for (const McpAcousticAnalysis::FRoomResult& Room : Result.Rooms)
    {
        Rooms.Add(MakeShared<FJsonValueObject>(McpAcousticAnalysis::RoomJson(Room, Result)));
    }
    Resp->SetArrayField(TEXT("rooms"), Rooms);
    Resp->SetNumberField(TEXT("cellSize"), Result.Grid.Cell);
    Resp->SetNumberField(TEXT("yaw"), McpRoundTo(Result.Grid.Frame.Rotator().Yaw, 10.0));
    Resp->SetNumberField(TEXT("portals"), Result.Segmentation.Portals.Num());
    Resp->SetNumberField(TEXT("seconds"), McpRoundTo(Result.Seconds, 100.0));
    const McpAcousticJudge::FVerdict Verdict = McpAcousticJudge::Judge(World, Result);
    TSharedPtr<FJsonObject> Proof = MakeShared<FJsonObject>();
    Proof->SetStringField(TEXT("verdict"), McpAcousticJudge::VerdictWord(Verdict));
    Proof->SetNumberField(TEXT("limited"), Verdict.Limited);
    Proof->SetArrayField(TEXT("rules"), Verdict.Rules);
    Resp->SetObjectField(bCompile ? TEXT("proof") : TEXT("audit"), Proof);
    int32 Indoor = 0;
    for (const McpAcousticAnalysis::FRoomResult& Room : Result.Rooms)
    {
        Indoor += Room.bOutdoors ? 0 : 1;
    }
    const FString Message = bCompile
        ? FString::Printf(TEXT("%d rooms read (%d indoors); %d Audio Volumes placed with reverbs fitted to the engine's own reverb; proof %s (%d rules missed, %d at the plate reverb's reach)."),
                          Result.Rooms.Num(), Indoor, Placed.Num(), McpAcousticJudge::VerdictWord(Verdict), Verdict.Failed, Verdict.Limited)
        : FString::Printf(TEXT("%d rooms read (%d indoors); audit %s: %d rules missed, %d at the plate reverb's reach."), Result.Rooms.Num(), Indoor,
                          McpAcousticJudge::VerdictWord(Verdict), Verdict.Failed, Verdict.Limited);
    Resp->SetStringField(TEXT("message"), Message);
    Self->SendAutomationResponse(Socket, RequestId, true, Message, Resp);
    return true;
}
} // namespace McpAudioHandlers
