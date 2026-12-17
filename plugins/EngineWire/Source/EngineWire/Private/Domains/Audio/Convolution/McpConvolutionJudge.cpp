// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_SUBMIX_CONVOLUTION_REVERB

#include "Domains/Audio/Convolution/McpConvolutionJudge.h"

#include "Dom/JsonValue.h"
#include "Domains/Audio/Acoustics/McpAcousticJudge.h"
#include "Domains/Audio/Convolution/McpConvolutionRoute.h"
#include "EffectConvolutionReverb.h"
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

void AddRule(FVerdict& Verdict, const TCHAR* Rule, int32 Room, bool bPass, const FString& Detail, bool bUnchecked = false)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("rule"), Rule);
    Out->SetNumberField(TEXT("room"), Room);
    Out->SetBoolField(TEXT("pass"), bPass && !bUnchecked);
    if (bUnchecked)
    {
        Out->SetBoolField(TEXT("unchecked"), true); // no measurement to judge it by: it does not pass
    }
    Out->SetStringField(TEXT("detail"), Detail);
    Verdict.Rules.Add(MakeShared<FJsonValueObject>(Out));
    Verdict.Failed += bPass && !bUnchecked ? 0 : 1;
}

void AddUnchecked(FVerdict& Verdict, const TCHAR* Rule, int32 Room, const FString& Detail) { AddRule(Verdict, Rule, Room, false, Detail, true); }

// The band furthest off (relative for times, in dB for C80) over every band the room's T30 is measured in; how many
// bands were compared (none: the rule has nothing to judge).
int32 Worst(const McpAcoustic::FBands& Played, const McpAcoustic::FBands& Room, const bool (&bRead)[Bands], bool bRelative, double& OutOff, int32& OutBand)
{
    OutOff = 0.0;
    OutBand = 0;
    int32 Compared = 0;
    for (int32 Band = 0; Band < Bands; ++Band)
    {
        if (!bRead[Band])
        {
            continue;
        }
        ++Compared;
        const double Off = bRelative ? (Room[Band] > 0.0 ? FMath::Abs(Played[Band] - Room[Band]) / Room[Band] : 0.0) : FMath::Abs(Played[Band] - Room[Band]);
        if (Off > OutOff || Compared == 1)
        {
            OutOff = Off;
            OutBand = Band;
        }
    }
    return Compared;
}

// One band rule over the bands the room's T30 is measured in: unchecked when there is none.
void BandRule(FVerdict& Verdict, const TCHAR* Rule, int32 Room, const McpAcoustic::FBands& Played, const McpAcoustic::FBands& Traced, const bool (&bRead)[Bands],
              bool bRelative, double Tolerance, const TCHAR* What, const FString& Over)
{
    double Off = 0.0;
    int32 Band = 0;
    if (Worst(Played, Traced, bRead, bRelative, Off, Band) == 0)
    {
        AddUnchecked(Verdict, Rule, Room, FString::Printf(TEXT("no band of the room's traced decay fell far enough to measure its T30: no %s to compare"), What) + Over);
        return;
    }
    const FString Detail = bRelative
        ? FString::Printf(TEXT("%s within %.1f%% in every measured band (furthest at %.0f Hz: %.2f s, the room's %.2f s)"), What, 100.0 * Off, McpAcoustic::BandHz[Band],
                          Played[Band], Traced[Band])
        : FString::Printf(TEXT("%s within %.1f dB in every measured band (furthest at %.0f Hz: %.1f dB, the room's %.1f dB)"), What, Off, McpAcoustic::BandHz[Band],
                          Played[Band], Traced[Band]);
    AddRule(Verdict, Rule, Room, Off <= Tolerance, Detail + Over);
}

// The rules for one route that wins over part of a room (Over: which and how much of it, when the room has more than
// one); bDominant: the one over most of the room, whose measure the reply gives as the room's played.
void JudgeVolume(FVerdict& Verdict, const McpAcousticAnalysis::FRoomResult& Room, const AAudioVolume& Volume, const FString& Over, bool bDominant)
{
    const FString Label = Volume.GetActorLabel();
    const McpConvolutionRoute::FRoute Route = McpConvolutionRoute::RouteOf(Volume);
    if (McpConvolutionRoute::Restricted(Route))
    {
        AddUnchecked(Verdict, TEXT("decay"), Room.Index, FString::Printf(TEXT("%s sends to a convolution reverb outside this caller's paths: it was not played"), *Label) + Over);
        return;
    }
    const FString Budget = McpConvolutionRoute::PastBudget(Route);
    if (!Route.Unsupported.IsEmpty() || !Budget.IsEmpty())
    {
        AddUnchecked(Verdict, TEXT("decay"), Room.Index, FString::Printf(TEXT("%s's convolution reverb was not measured: %s"), *Label,
                     Route.Unsupported.IsEmpty() ? *Budget : *Route.Unsupported) + Over);
        return;
    }
    TArray<float> Left, Right;
    double SampleRate = 48000.0;
    FString Error;
    if (!McpConvolutionPlay::Play(*Route.Preset, Left, Right, SampleRate, Error))
    {
        AddRule(Verdict, TEXT("decay"), Room.Index, false, FString::Printf(TEXT("%s's convolution reverb could not be played: %s"), *Label, *Error) + Over);
        return;
    }
    McpConvolutionPlay::FMeasure Played = McpConvolutionPlay::Measure(Left, Right, SampleRate);
    Played.LevelDb += 20.0 * FMath::LogX(10.0, Route.Gain); // the send's level scales what reaches the reverb
    const McpConvolutionPlay::FMeasure Traced = McpConvolutionPlay::MeasureTraced(Room.Responses);
    if (bDominant)
    {
        Verdict.Played.Add(Room.Index, Played);
    }
    // A T30 the played response only estimates is no match for one the room measured.
    TArray<FString> Unmeasured;
    for (int32 Band = 0; Band < Bands; ++Band)
    {
        if (Traced.bT30[Band] && !Played.bT30[Band])
        {
            Unmeasured.Add(FString::Printf(TEXT("%.0f Hz"), McpAcoustic::BandHz[Band]));
        }
    }
    if (Unmeasured.Num() > 0)
    {
        AddUnchecked(Verdict, TEXT("decay"), Room.Index, FString::Printf(TEXT("%s plays a decay whose T30 is not measured at %s (it did not fall 35 dB)"), *Label,
                     *FString::Join(Unmeasured, TEXT(", "))) + Over);
    }
    else
    {
        // Read over the span the room's T30 was (T30Over): where the room's decay levels off near -35 dB, a played
        // curve a hundredth of a dB higher would read its own T30 over a span that ends much later.
        BandRule(Verdict, TEXT("decay"), Room.Index, McpConvolutionPlay::T30Over(Played, Traced), Traced.T30, Traced.bT30, true, 0.05,
                 *FString::Printf(TEXT("%s plays T30 (read over the room's -5 to -35 dB span)"), *Label), Over);
    }
    BandRule(Verdict, TEXT("early"), Room.Index, Played.Edt, Traced.Edt, Traced.bT30, true, 0.05, TEXT("EDT"), Over);
    BandRule(Verdict, TEXT("clarity"), Room.Index, Played.C80, Traced.C80, Traced.bT30, false, 1.0, TEXT("C80"), Over);
    AddRule(Verdict, TEXT("level"), Room.Index, FMath::Abs(Played.LevelDb - Traced.LevelDb) <= 1.0,
            FString::Printf(TEXT("reflected sound %.1f dB over the direct sound at 1 m; the room's %.1f dB"), Played.LevelDb, Traced.LevelDb) + Over);
    AddRule(Verdict, TEXT("onset"), Room.Index, FMath::Abs(Played.OnsetMs - Traced.OnsetMs) <= 2.0,
            FString::Printf(TEXT("first reflection at %.1f ms; the room's %.1f ms"), Played.OnsetMs, Traced.OnsetMs) + Over);
    const FInteriorSettings& Interior = Volume.GetInteriorSettings();
    const double VolumeDb = 20.0 * FMath::LogX(10.0, FMath::Max(Interior.ExteriorVolume, 1e-6f)) - 20.0 * FMath::LogX(10.0, FMath::Max(Room.ExteriorVolume, 1e-6));
    const double Octaves = FMath::Abs(FMath::Log2(FMath::Max(Interior.ExteriorLPF, 1.0f) / FMath::Max(Room.ExteriorLpfHz, 1.0)));
    AddRule(Verdict, TEXT("insulation"), Room.Index, FMath::Abs(VolumeDb) <= 1.5 && Octaves <= 1.0 / 3.0,
            FString::Printf(TEXT("exterior volume %.3f and low-pass %.0f Hz; the room's walls and openings give %.3f and %.0f Hz"), Interior.ExteriorVolume,
                            Interior.ExteriorLPF, Room.ExteriorVolume, Room.ExteriorLpfHz) + Over);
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
    TArray<TSharedPtr<FJsonValue>> Measured;
    for (int32 Band = 0; Band < Bands; ++Band)
    {
        Measured.Add(MakeShared<FJsonValueBoolean>(Measure.bT30[Band]));
    }
    Out->SetArrayField(TEXT("t30Measured"), Measured);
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
        if (Room.bOutdoors)
        {
            continue;
        }
        if (Room.Responses.Num() == 0)
        {
            AddUnchecked(Verdict, TEXT("decay"), Room.Index, McpAcousticJudge::UncheckedText(Room));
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
                else if (Volume->GetPriority() == Top->GetPriority() && !McpConvolutionRoute::SameRoute(*Volume, *Top))
                {
                    bTie = true;
                }
            }
            Conflicts += bTie ? 1 : 0;
            if (Top && McpConvolutionRoute::RouteOf(*Top).Preset)
            {
                ++Covered;
                ++Count.FindOrAdd(Top);
            }
        }
        const double Share = Room.Samples.Num() > 0 ? double(Covered) / Room.Samples.Num() : 0.0;
        AddRule(Verdict, TEXT("coverage"), Room.Index, Share >= 0.95,
                FString::Printf(TEXT("%.0f%% of %d spots drawn evenly from the room's air are under a volume sending to a convolution reverb"), 100.0 * Share, Room.Samples.Num()));
        AddRule(Verdict, TEXT("conflict"), Room.Index, Conflicts == 0, FString::Printf(TEXT("%d spots under two top-priority volumes with different convolution routes"), Conflicts));
        // Grouped by the whole route (submix, preset, level), so a group is all within the caller's paths or all outside.
        const TArray<TPair<AAudioVolume*, double>> Groups = McpAcousticJudge::Winners(Count, Room.Samples.Num(), McpConvolutionRoute::SameRoute);
        for (int32 G = 0; G < Groups.Num(); ++G)
        {
            JudgeVolume(Verdict, Room, *Groups[G].Key, McpAcousticJudge::ShareText(*Groups[G].Key, Groups.Num(), Groups[G].Value), G == 0);
        }
    }
    return Verdict;
}
} // namespace McpConvolutionJudge

#endif
