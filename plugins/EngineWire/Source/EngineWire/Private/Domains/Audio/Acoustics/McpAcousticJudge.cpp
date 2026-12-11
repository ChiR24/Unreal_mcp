// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticJudge.h"

#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Sound/AudioVolume.h"
#include "Sound/ReverbEffect.h"

namespace McpAcousticJudge
{
namespace
{
void AddRule(FVerdict& Verdict, const TCHAR* Rule, int32 Room, bool bPass, const FString& Detail, bool bLimit = false)
{
    bLimit = bLimit && !bPass;
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("rule"), Rule);
    Out->SetNumberField(TEXT("room"), Room);
    Out->SetBoolField(TEXT("pass"), bPass);
    if (bLimit)
    {
        Out->SetBoolField(TEXT("limit"), true);
    }
    Out->SetStringField(TEXT("detail"), bLimit ? Detail + TEXT(" (at the plate reverb's reach)") : Detail);
    Verdict.Rules.Add(MakeShared<FJsonValueObject>(Out));
    Verdict.Failed += bPass || bLimit ? 0 : 1;
    Verdict.Limited += bLimit ? 1 : 0;
}

// A rule with no measurement to judge it by: it does not pass, and says why.
void AddUnchecked(FVerdict& Verdict, const TCHAR* Rule, int32 Room, const FString& Detail)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("rule"), Rule);
    Out->SetNumberField(TEXT("room"), Room);
    Out->SetBoolField(TEXT("pass"), false);
    Out->SetBoolField(TEXT("unchecked"), true);
    Out->SetStringField(TEXT("detail"), Detail);
    Verdict.Rules.Add(MakeShared<FJsonValueObject>(Out));
    ++Verdict.Failed;
}

McpAcousticReverb::FParams ParamsOf(const UReverbEffect& Effect, float Volume)
{
    McpAcousticReverb::FParams Out;
    Out.DecayTime = Effect.DecayTime;
    Out.DecayHFRatio = Effect.DecayHFRatio;
    Out.AirAbsorptionGainHF = Effect.AirAbsorptionGainHF;
    Out.ReflectionsGain = Effect.ReflectionsGain;
    Out.GainHF = Effect.GainHF;
    Out.ReflectionsDelay = Effect.ReflectionsDelay;
    Out.LateDelay = Effect.LateDelay;
    Out.Gain = Effect.Gain;
    Out.LateGain = Effect.LateGain;
    Out.Density = Effect.Density;
    Out.Diffusion = Effect.Diffusion;
    Out.Volume = Volume;
    Out.bBypassEarlyReflections = Effect.bBypassEarlyReflections;
    Out.bBypassLateReflections = Effect.bBypassLateReflections;
    return Out;
}

double Db(double Ratio) { return Ratio > 0.0 ? 10.0 * FMath::LogX(10.0, Ratio) : -999.0; }

double Off(double Value, double Target) { return Target > 0.0 ? FMath::Abs(Value - Target) / Target : 1.0; }

// What a listener in the volume hears of its reverb: none when it applies none, else its effect at its level.
bool SameWet(const FReverbSettings& A, const FReverbSettings& B)
{
    const bool bA = A.bApplyReverb && A.ReverbEffect, bB = B.bApplyReverb && B.ReverbEffect;
    return bA == bB && (!bA || (A.ReverbEffect == B.ReverbEffect && FMath::IsNearlyEqual(A.Volume, B.Volume)));
}

// Two volumes play the same where their reverb, its level and their insulation are the same.
bool SameReverb(const AAudioVolume& A, const AAudioVolume& B)
{
    const FReverbSettings &ReverbA = A.GetReverbSettings(), &ReverbB = B.GetReverbSettings();
    const FInteriorSettings &InteriorA = A.GetInteriorSettings(), &InteriorB = B.GetInteriorSettings();
    return ReverbA.ReverbEffect == ReverbB.ReverbEffect && FMath::IsNearlyEqual(ReverbA.Volume, ReverbB.Volume) &&
           FMath::IsNearlyEqual(InteriorA.ExteriorVolume, InteriorB.ExteriorVolume) && FMath::IsNearlyEqual(InteriorA.ExteriorLPF, InteriorB.ExteriorLPF);
}

// The rules for one volume that wins over part of a room (Over: which and how much of it, when the room has more than
// one). A Reverb Effect outside a path-restricted caller's paths is not read: the level is the caller's, the effect need
// not be.
void JudgeVolume(FVerdict& Verdict, const McpAcousticAnalysis::FRoomResult& Room, const AAudioVolume& Volume, const FString& Over)
{
    const FString Label = Volume.GetActorLabel();
    Verdict.Volumes.AddUnique(Label);
    const FReverbSettings& Settings = Volume.GetReverbSettings();
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Settings.ReverbEffect))
    {
        AddUnchecked(Verdict, TEXT("decay"), Room.Index, FString::Printf(TEXT("%s's Reverb Effect is outside this caller's paths: it was not played"), *Label) + Over);
        return;
    }
    const McpAcousticReverb::FParams Params = ParamsOf(*Settings.ReverbEffect, Settings.Volume);
    const McpAcousticReverb::FHeard Heard = McpAcousticReverb::Listen(Params, Room.Target.MixingTime);
    const McpAcousticReverb::FTarget& Target = Room.Target;
    // Best is what the plate reverb plays at its best fit to this room: a miss no larger than its own is its reach.
    const McpAcousticReverb::FHeard& Best = Room.Heard;
    const bool bBest = Room.bFitted && Best.bT30Read;
    const double DecayError = Off(Heard.T30Mid, Target.T30Mid);
    if (!Heard.bT30Read)
    {
        AddUnchecked(Verdict, TEXT("decay"), Room.Index, FString::Printf(TEXT("%s plays a mid-band decay that did not fall 35 dB in 25 s: its T30 is not measured; the room's is %.2f s"),
                     *Label, Target.T30Mid) + Over);
    }
    else
    {
        AddRule(Verdict, TEXT("decay"), Room.Index, DecayError <= 0.05,
                FString::Printf(TEXT("%s plays T30 %.2f s; the room's is %.2f s (%.1f%% off)"), *Label, Heard.T30Mid, Target.T30Mid, 100.0 * DecayError) + Over,
                bBest && Off(Best.T30Mid, Target.T30Mid) > 0.05 && Off(Heard.T30Mid, Best.T30Mid) <= 0.03);
    }
    if (!Target.bHighRead || !Heard.bT30Read || !Heard.bHighRead)
    {
        AddUnchecked(Verdict, TEXT("high"), Room.Index, FString::Printf(TEXT("high over mid T30 is not measured in %s (a decay that did not fall 35 dB): only estimated"),
                     !Target.bHighRead ? TEXT("the room") : *FString::Printf(TEXT("what %s plays"), *Label)) + Over);
    }
    else
    {
        AddRule(Verdict, TEXT("high"), Room.Index, Off(Heard.T30HighRatio, Target.T30HighRatio) <= 0.10,
                FString::Printf(TEXT("high over mid T30 %.2f; the room's %.2f"), Heard.T30HighRatio, Target.T30HighRatio) + Over,
                bBest && Best.bHighRead && Off(Best.T30HighRatio, Target.T30HighRatio) > 0.10 && Off(Heard.T30HighRatio, Best.T30HighRatio) <= 0.05);
    }
    AddRule(Verdict, TEXT("balance"), Room.Index, FMath::Abs(Heard.EarlyLateDb - Target.EarlyLateDb) <= 2.0,
            FString::Printf(TEXT("early over late %.1f dB; the room's %.1f dB"), Heard.EarlyLateDb, Target.EarlyLateDb) + Over,
            bBest && FMath::Abs(Best.EarlyLateDb - Target.EarlyLateDb) > 2.0 && FMath::Abs(Heard.EarlyLateDb - Best.EarlyLateDb) <= 1.0);
    const double Level = Db(Settings.Volume * Settings.Volume * Heard.WetEnergy), Wanted = Db(Target.WetOverDry);
    const double BestLevel = Db(double(Room.Reverb.Volume) * Room.Reverb.Volume * Best.WetEnergy);
    AddRule(Verdict, TEXT("level"), Room.Index, FMath::Abs(Level - Wanted) <= 2.0,
            FString::Printf(TEXT("wet %.1f dB over the direct sound at 1 m; the room's reflected sound %.1f dB"), Level, Wanted) + Over,
            bBest && FMath::Abs(BestLevel - Wanted) > 2.0 && FMath::Abs(Level - BestLevel) <= 1.0);
    const double DelayMs = 1000.0 * (Params.ReflectionsDelay - Target.ReflectionsDelay);
    // A bypassed early section plays no first reflection, whatever delay it stores.
    AddRule(Verdict, TEXT("delay"), Room.Index, !Params.bBypassEarlyReflections && FMath::Abs(DelayMs) <= 2.0,
            (Params.bBypassEarlyReflections ? FString::Printf(TEXT("%s bypasses its early reflections: no first reflection plays; the room's at %.1f ms"), *Label, 1000.0 * Target.ReflectionsDelay)
                                            : FString::Printf(TEXT("first reflection at %.1f ms; the room's %.1f ms"), 1000.0 * Params.ReflectionsDelay, 1000.0 * Target.ReflectionsDelay)) + Over);
    const FInteriorSettings& Interior = Volume.GetInteriorSettings();
    const double VolumeDb = 20.0 * FMath::LogX(10.0, FMath::Max(Interior.ExteriorVolume, 1e-6f)) - 20.0 * FMath::LogX(10.0, FMath::Max(Room.ExteriorVolume, 1e-6));
    const double Octaves = FMath::Abs(FMath::Log2(FMath::Max(Interior.ExteriorLPF, 1.0f) / FMath::Max(Room.ExteriorLpfHz, 1.0)));
    AddRule(Verdict, TEXT("insulation"), Room.Index, FMath::Abs(VolumeDb) <= 1.5 && Octaves <= 1.0 / 3.0,
            FString::Printf(TEXT("exterior volume %.3f and low-pass %.0f Hz; the room's walls and openings give %.3f and %.0f Hz"), Interior.ExteriorVolume,
                            Interior.ExteriorLPF, Room.ExteriorVolume, Room.ExteriorLpfHz) + Over);
}
} // namespace

FString ShareText(const AAudioVolume& Volume, int32 Groups, double Share)
{
    return Groups > 1 ? FString::Printf(TEXT(" (%s, over %.0f%% of the room)"), *Volume.GetActorLabel(), 100.0 * Share) : FString();
}

FString UncheckedText(const McpAcousticAnalysis::FRoomResult& Room)
{
    // Its own reason, not its notes (which also say what its insulation could not reach).
    const TCHAR* Why = Room.Receivers.Num() == 0 ? TEXT("too small for a receiver a metre from its source")
                                                 : TEXT("its traced decay did not fall 35 dB at 500 Hz and 1 kHz");
    return FString::Printf(TEXT("the room's decay could not be read (%s): no reverb can be judged against it"), Why);
}

const TCHAR* VerdictWord(const FVerdict& Verdict) { return Verdict.Failed > 0 ? TEXT("fail") : Verdict.Limited > 0 ? TEXT("limited") : TEXT("pass"); }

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
        if (!Room.bDecayRead)
        {
            AddUnchecked(Verdict, TEXT("decay"), Room.Index, UncheckedText(Room));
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
                else if (Volume->GetPriority() == Top->GetPriority() && !SameWet(Volume->GetReverbSettings(), Top->GetReverbSettings()))
                {
                    bTie = true;
                }
            }
            Conflicts += bTie ? 1 : 0;
            if (Top && Top->GetReverbSettings().bApplyReverb && Top->GetReverbSettings().ReverbEffect)
            {
                ++Covered;
                ++Count.FindOrAdd(Top);
            }
        }
        const double Share = Room.Samples.Num() > 0 ? double(Covered) / Room.Samples.Num() : 0.0;
        AddRule(Verdict, TEXT("coverage"), Room.Index, Share >= 0.95,
                FString::Printf(TEXT("%.0f%% of %d spots drawn evenly from the room's air are under a volume with a reverb"), 100.0 * Share, Room.Samples.Num()));
        AddRule(Verdict, TEXT("conflict"), Room.Index, Conflicts == 0,
                FString::Printf(TEXT("%d spots under two top-priority volumes with different reverbs or wet levels"), Conflicts));
        const TArray<TPair<AAudioVolume*, double>> Groups = Winners(Count, Room.Samples.Num(), SameReverb);
        for (const TPair<AAudioVolume*, double>& Group : Groups)
        {
            JudgeVolume(Verdict, Room, *Group.Key, ShareText(*Group.Key, Groups.Num(), Group.Value));
        }
    }
    return Verdict;
}
} // namespace McpAcousticJudge
