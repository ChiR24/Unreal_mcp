// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"
#include "Domains/Audio/Acoustics/McpAcousticJudge.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Outputs/McpAudioOutputs.h"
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
        const FString Folder = McpAudioOutputs::FolderFor(Payload, TEXT("/Game/Audio/Acoustics"), *World);
        const TArray<FName> Tags = {AcousticsTag, FName(*CompileTag(Options.Prefix))};
        McpAudioOutputs::FOutputs Outputs(McpAudioOutputs::OwnerOf(CompileTag(Options.Prefix), *World));
        // Everything is checked before anything changes: the volumes a rerun replaces, each room's reverb effect, and
        // a priority for each volume.
        TArray<AActor*> Old;
        if (!McpAcousticPlace::OwnTagged(World, AAudioVolume::StaticClass(), Tags[1], Old, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("PATH_NOT_PERMITTED"));
            return true;
        }
        TArray<const McpAcousticAnalysis::FRoomResult*> Compiled;
        for (const McpAcousticAnalysis::FRoomResult& Room : Result.Rooms)
        {
            if (Room.bFitted)
            {
                Compiled.Add(&Room);
            }
        }
        // A rerun replaces every volume of the prefix: one that would take the reverb from an indoor room it cannot read
        // keeps them. A room it cannot read that no earlier volume plays a reverb over loses nothing: it goes ahead, the
        // room reported unchecked as on a first compile.
        TArray<FString> Losing;
        for (const McpAcousticAnalysis::FRoomResult* Room : McpAcousticPlace::LosingReverb(Result, [&Old](const FVector& At) { return McpAcousticPlace::PlaysReverbAt(Old, At); }))
        {
            Losing.Add(FString::Printf(TEXT("room %d: %s"), Room->Index, *McpAcousticJudge::UncheckedText(*Room)));
        }
        if (Losing.Num() > 0)
        {
            Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s. The %d Audio Volumes an earlier compile with prefix %s placed play a reverb there and were kept: "
                                      "give a region and cellSize that read these rooms, or a minRoomVolume above theirs to leave them out. Nothing was changed."),
                                      *FString::Join(Losing, TEXT("; ")), Old.Num(), *Options.Prefix), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        for (const McpAcousticAnalysis::FRoomResult* Room : Compiled)
        {
            float Priority = 0.0f;
            if (!Outputs.Check(Folder, EffectName(Options.Prefix, *Room), UReverbEffect::StaticClass(), Error, Code))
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
        // The effects are written and saved before the level changes; a later failure puts each back as it was.
        TArray<UReverbEffect*> Effects;
        for (const McpAcousticAnalysis::FRoomResult* Room : Compiled)
        {
            UReverbEffect* Effect = Outputs.Take<UReverbEffect>(Folder, EffectName(Options.Prefix, *Room), Error, Code);
            if (!Effect)
            {
                Self->SendAutomationError(Socket, RequestId, Error + Outputs.Restore() + TEXT(" The level's volumes were not changed."), Code);
                return true;
            }
            WriteEffect(*Effect, Room->Reverb);
            Effects.Add(Effect);
            Assets.Add(MakeShared<FJsonValueString>(Effect->GetPathName()));
        }
        if (!Outputs.Save(Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error + Outputs.Restore() + TEXT(" The level's volumes were not changed."), TEXT("SAVE_FAILED"));
            return true;
        }
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Acoustics")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        McpAcousticPlace::FReplacement Replacement(World, Old);
        for (int32 R = 0; R < Compiled.Num(); ++R)
        {
            const McpAcousticAnalysis::FRoomResult& Room = *Compiled[R];
            for (int32 B = 0; B < Room.Boxes.Num(); ++B)
            {
                AAudioVolume* Volume = McpAcousticPlace::PlaceVolume(World, Result, Room, Room.Boxes[B], McpAcousticPlace::BoxLabel(Options.Prefix, Room, B), Tags, Error);
                if (!Volume)
                {
                    const FString Level = Replacement.Discard(TEXT("volumes")); // the new volumes go before the effects they play are put back
                    Self->SendAutomationError(Socket, RequestId, Error + Outputs.Restore() + Level, TEXT("SPAWN_FAILED"));
                    return true;
                }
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
        Replacement.Commit(Resp);
        Outputs.Keep();
        McpAcousticPlace::DescribeUndo(Transaction, Outputs.Assets(), Resp); // the step holds the volumes; the effects saved before it stay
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
