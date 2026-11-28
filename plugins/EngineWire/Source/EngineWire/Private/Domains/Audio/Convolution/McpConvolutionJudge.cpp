// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Convolution/McpConvolutionJudge.h"

#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Sound/AudioVolume.h"
#include "Sound/SoundSubmix.h"
#include "SubmixEffects/SubmixEffectConvolutionReverb.h"

namespace McpConvolutionJudge
{
namespace
{
using McpAcoustic::Bands;

void AddRule(FVerdict& Verdict, const TCHAR* Rule, int32 Room, bool bPass, const FString& Detail)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("rule"), Rule);
    Out->SetNumberField(TEXT("room"), Room);
    Out->SetBoolField(TEXT("pass"), bPass);
    Out->SetStringField(TEXT("detail"), Detail);
    Verdict.Rules.Add(MakeShared<FJsonValueObject>(Out));
    Verdict.Failed += bPass ? 0 : 1;
}

// The convolution preset a volume's listener-inside sends reach first, through the submix's effect chain.
const USubmixEffectConvolutionReverbPreset* ConvolutionOf(const AAudioVolume& Volume)
{
    for (const FAudioVolumeSubmixSendSettings& Sends : Volume.GetSubmixSendSettings())
    {
        if (Sends.ListenerLocationState != EAudioVolumeLocationState::InsideTheVolume)
        {
            continue;
        }
        for (const FSoundSubmixSendInfo& Send : Sends.SubmixSends)
        {
            const USoundSubmix* Submix = Cast<USoundSubmix>(Send.SoundSubmix);
            for (int32 I = 0; Submix && I < Submix->SubmixEffectChain.Num(); ++I)
            {
                if (const USubmixEffectConvolutionReverbPreset* Preset = Cast<USubmixEffectConvolutionReverbPreset>(Submix->SubmixEffectChain[I]))
                {
                    return Preset;
                }
            }
        }
    }
    return nullptr;
}

// The band furthest off (relative for times, in dB for C80), for every band the room's T30 is read in.
void Worst(const McpAcoustic::FBands& Played, const McpAcoustic::FBands& Room, const bool (&bRead)[Bands], bool bRelative, double& OutOff, int32& OutBand)
{
    OutOff = 0.0;
    OutBand = 0;
    for (int32 Band = 0; Band < Bands; ++Band)
    {
        const double Off = bRelative ? (Room[Band] > 0.0 ? FMath::Abs(Played[Band] - Room[Band]) / Room[Band] : 0.0) : FMath::Abs(Played[Band] - Room[Band]);
        if (bRead[Band] && Off > OutOff)
        {
            OutOff = Off;
            OutBand = Band;
        }
    }
}
} // namespace

TSharedPtr<FJsonObject> MeasureJson(const McpConvolutionPlay::FMeasure& Measure)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    const auto Array = [](const McpAcoustic::FBands& Values, double Scale)
    {
        TArray<TSharedPtr<FJsonValue>> Items;
        for (int32 Band = 0; Band < Bands; ++Band)
        {
            Items.Add(MakeShared<FJsonValueNumber>(McpRoundTo(Values[Band], Scale)));
        }
        return Items;
    };
    Out->SetArrayField(TEXT("t30"), Array(Measure.T30, 100.0));
    Out->SetArrayField(TEXT("edt"), Array(Measure.Edt, 100.0));
    Out->SetArrayField(TEXT("c80"), Array(Measure.C80, 10.0));
    Out->SetNumberField(TEXT("levelDb"), McpRoundTo(Measure.LevelDb, 10.0));
    Out->SetNumberField(TEXT("onsetMs"), McpRoundTo(Measure.OnsetMs, 10.0));
    Out->SetNumberField(TEXT("iacc"), McpRoundTo(Measure.Iacc, 100.0));
    return Out;
}

FVerdict Judge(UWorld* World, const McpAcousticAnalysis::FResult& Result)
{
    FVerdict Verdict;
    TArray<AAudioVolume*> Volumes;
    for (TActorIterator<AAudioVolume> It(World); It; ++It)
    {
        if (It->GetEnabled())
        {
            Volumes.Add(*It);
        }
    }
    for (const McpAcousticAnalysis::FRoomResult& Room : Result.Rooms)
    {
        if (Room.bOutdoors || Room.Responses.Num() == 0)
        {
            continue;
        }
        TMap<AAudioVolume*, int32> Count;
        int32 Covered = 0, Conflicts = 0;
        for (const FVector& At : Room.Samples)
        {
            AAudioVolume* Top = nullptr;
            bool bTie = false;
            for (AAudioVolume* Volume : Volumes)
            {
                if (!Volume->EncompassesPoint(At))
                {
                    continue;
                }
                if (!Top || Volume->GetPriority() > Top->GetPriority())
                {
                    Top = Volume;
                    bTie = false;
                }
                else if (Volume->GetPriority() == Top->GetPriority() && ConvolutionOf(*Volume) != ConvolutionOf(*Top))
                {
                    bTie = true;
                }
            }
            Conflicts += bTie ? 1 : 0;
            if (Top && ConvolutionOf(*Top))
            {
                ++Covered;
                ++Count.FindOrAdd(Top);
            }
        }
        const double Share = Room.Samples.Num() > 0 ? double(Covered) / Room.Samples.Num() : 0.0;
        AddRule(Verdict, TEXT("coverage"), Room.Index, Share >= 0.95, FString::Printf(TEXT("%.0f%% of the room's air is under a volume sending to a convolution reverb"), 100.0 * Share));
        AddRule(Verdict, TEXT("conflict"), Room.Index, Conflicts == 0, FString::Printf(TEXT("%d spots under two top-priority volumes with different convolution reverbs"), Conflicts));
        AAudioVolume* Main = nullptr;
        for (const TPair<AAudioVolume*, int32>& Pair : Count)
        {
            Main = !Main || Pair.Value > Count[Main] ? Pair.Key : Main;
        }
        TArray<float> Left, Right;
        double SampleRate = 48000.0;
        FString Error;
        if (!Main || !McpConvolutionPlay::Play(*ConvolutionOf(*Main), Left, Right, SampleRate, Error))
        {
            continue;
        }
        const McpConvolutionPlay::FMeasure Played = McpConvolutionPlay::Measure(Left, Right, SampleRate);
        const McpConvolutionPlay::FMeasure Traced = McpConvolutionPlay::MeasureTraced(Room.Responses);
        Verdict.Played.Add(Room.Index, Played);
        const FString Label = Main->GetActorLabel();
        double Off = 0.0;
        int32 Band = 0;
        Worst(Played.T30, Traced.T30, Traced.bT30, true, Off, Band);
        AddRule(Verdict, TEXT("decay"), Room.Index, Off <= 0.05, FString::Printf(TEXT("%s plays T30 within %.1f%% of the room's in every band (furthest at %.0f Hz: %.2f s, the room's %.2f s)"),
                *Label, 100.0 * Off, McpAcoustic::BandHz[Band], Played.T30[Band], Traced.T30[Band]));
        Worst(Played.Edt, Traced.Edt, Traced.bT30, true, Off, Band);
        AddRule(Verdict, TEXT("early"), Room.Index, Off <= 0.05, FString::Printf(TEXT("EDT within %.1f%% in every band (furthest at %.0f Hz: %.2f s, the room's %.2f s)"),
                100.0 * Off, McpAcoustic::BandHz[Band], Played.Edt[Band], Traced.Edt[Band]));
        Worst(Played.C80, Traced.C80, Traced.bT30, false, Off, Band);
        AddRule(Verdict, TEXT("clarity"), Room.Index, Off <= 1.0, FString::Printf(TEXT("C80 within %.1f dB in every band (furthest at %.0f Hz: %.1f dB, the room's %.1f dB)"),
                Off, McpAcoustic::BandHz[Band], Played.C80[Band], Traced.C80[Band]));
        AddRule(Verdict, TEXT("level"), Room.Index, FMath::Abs(Played.LevelDb - Traced.LevelDb) <= 1.0,
                FString::Printf(TEXT("reflected sound %.1f dB over the direct sound at 1 m; the room's %.1f dB"), Played.LevelDb, Traced.LevelDb));
        AddRule(Verdict, TEXT("onset"), Room.Index, FMath::Abs(Played.OnsetMs - Traced.OnsetMs) <= 2.0,
                FString::Printf(TEXT("first reflection at %.1f ms; the room's %.1f ms"), Played.OnsetMs, Traced.OnsetMs));
        const FInteriorSettings& Interior = Main->GetInteriorSettings();
        const double VolumeDb = 20.0 * FMath::LogX(10.0, FMath::Max(Interior.ExteriorVolume, 1e-6f)) - 20.0 * FMath::LogX(10.0, FMath::Max(Room.ExteriorVolume, 1e-6));
        const double Octaves = FMath::Abs(FMath::Log2(FMath::Max(Interior.ExteriorLPF, 1.0f) / FMath::Max(Room.ExteriorLpfHz, 1.0)));
        AddRule(Verdict, TEXT("insulation"), Room.Index, FMath::Abs(VolumeDb) <= 1.5 && Octaves <= 1.0 / 3.0,
                FString::Printf(TEXT("exterior volume %.3f and low-pass %.0f Hz; the room's walls and openings give %.3f and %.0f Hz"), Interior.ExteriorVolume,
                                Interior.ExteriorLPF, Room.ExteriorVolume, Room.ExteriorLpfHz));
    }
    return Verdict;
}
} // namespace McpConvolutionJudge
