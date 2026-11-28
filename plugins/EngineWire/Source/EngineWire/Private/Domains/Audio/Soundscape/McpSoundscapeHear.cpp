// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Soundscape/McpSoundscapeShared.h"

#include "Async/ParallelFor.h"
#include "AudioDefines.h"
#include "Domains/Audio/McpAudioFft.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Sound/AudioVolume.h"

namespace McpSoundscape
{
namespace
{
// The Audio Volumes' volume and low-pass on a sound at Sound heard at Listener, as FActiveSound::HandleInteriorVolumes
// settles them.
double ZoneFactor(UWorld* World, const FVector& Sound, const FVector& Listener, double& OutLpfHz)
{
    FInteriorSettings AtListener, AtSound;
    const AAudioVolume* ListenerVolume = World->GetAudioSettings(Listener, nullptr, &AtListener);
    const AAudioVolume* SoundVolume = World->GetAudioSettings(Sound, nullptr, &AtSound);
    if (ListenerVolume == SoundVolume)
    {
        OutLpfHz = MAX_FILTER_FREQUENCY;
        return 1.0;
    }
    if (AtSound.bIsWorldSettings)
    {
        OutLpfHz = AtListener.ExteriorLPF;
        return AtListener.ExteriorVolume;
    }
    OutLpfHz = FMath::Min(AtSound.InteriorLPF, AtListener.ExteriorLPF);
    return double(AtSound.InteriorVolume) * AtListener.ExteriorVolume;
}
} // namespace

double LowPassShare(const TArray<double>* Spectrum, double SpectrumRate, double CutoffHz, double MixerRate)
{
    if (CutoffHz >= MAX_FILTER_FREQUENCY)
    {
        return 1.0;
    }
    // Yn = Xn + B1 (Yn-1 - Xn), B1 = exp(-pi min(1, 2 fc / fs)): |H|^2 = (1 - B1)^2 / (1 - 2 B1 cos w + B1^2).
    const double B1 = FMath::Exp(-PI * FMath::Clamp(2.0 * CutoffHz / MixerRate, 0.0, 1.0));
    auto Response = [&](double Hz)
    {
        const double W = 2.0 * PI * FMath::Min(Hz, 0.5 * MixerRate) / MixerRate;
        return FMath::Square(1.0 - B1) / (1.0 - 2.0 * B1 * FMath::Cos(W) + B1 * B1);
    };
    if (!Spectrum || Spectrum->Num() < 2)
    {
        // A flat spectrum up to 20 kHz.
        double Sum = 0.0;
        constexpr int32 Steps = 2000;
        for (int32 I = 0; I < Steps; ++I)
        {
            Sum += Response((I + 0.5) * 20000.0 / Steps);
        }
        return Sum / Steps;
    }
    const int32 Size = 2 * (Spectrum->Num() - 1);
    double Total = 0.0, Passed = 0.0;
    for (int32 K = 1; K < Spectrum->Num(); ++K)
    {
        const double P = (*Spectrum)[K];
        Total += P;
        Passed += P * Response(McpAudioFft::BinHz(K, Size, SpectrumRate));
    }
    return Total > 0.0 ? Passed / Total : 1.0;
}

bool Gain(UWorld* World, const FVoice& Voice, const FVector& Listener, double& OutGain)
{
    OutGain = 0.0;
    const FSoundAttenuationSettings& S = Voice.Settings;
    // The engine culls a sound beyond its attenuation's reach (FAudioDevice::LocationIsAudible): no voice there.
    if (S.bAttenuate && FVector::Dist(Voice.At, Listener) > S.GetMaxDimension())
    {
        return false;
    }
    double G = Voice.Volume;
    if (S.bAttenuate)
    {
        G *= S.Evaluate(FTransform(Voice.At), Listener, 1.f);
    }
    // The low-pass the mixer applies: the lowest of the occlusion's and the ambient zone's (FSoundSource's LPF).
    double Cutoff = MAX_FILTER_FREQUENCY;
    if (S.bEnableOcclusion)
    {
        // FActiveSound::CheckOcclusion: a test trace from the sound to the listener on the attenuation's channel,
        // ignoring the sound's owner.
        FCollisionQueryParams Params(SCENE_QUERY_STAT(McpSoundscapeOcclusion), S.bUseComplexCollisionForOcclusion);
        if (Voice.Owner)
        {
            Params.AddIgnoredActor(Voice.Owner);
        }
        if (World->LineTraceTestByChannel(Voice.At, Listener, S.OcclusionTraceChannel, Params))
        {
            G *= S.OcclusionVolumeAttenuation;
            static const IConsoleVariable* Scale = IConsoleManager::Get().FindConsoleVariable(TEXT("au.EnableOcclusionFilterScale"));
            Cutoff = FMath::Min(Cutoff, double(S.OcclusionLowPassFilterFrequency) * (Scale && Scale->GetInt() == 1 ? 0.25 : 1.0));
        }
    }
    if (Voice.bInterior)
    {
        double ZoneLpf = MAX_FILTER_FREQUENCY;
        G *= ZoneFactor(World, Voice.At, Listener, ZoneLpf);
        Cutoff = FMath::Min(Cutoff, ZoneLpf);
    }
    OutGain = G * FMath::Sqrt(LowPassShare(Voice.Spectrum.Get(), Voice.SpectrumRate, Cutoff));
    return true;
}

FHeard Hear(UWorld* World, const FOptions& Options, const FSite& Site, const TArray<FVoice>& Voices)
{
    const int32 NL = Options.Layers.Num(), NS = Site.Listeners.Num();
    FHeard Out;
    Out.Layers.SetNum(NL);
    Out.Voices.Init(0, NS);
    TArray<TArray<double>> Intensity;
    Intensity.SetNum(NL);
    for (int32 L = 0; L < NL; ++L)
    {
        Intensity[L].Init(0.0, NS);
    }
    ParallelFor(NS, [&](int32 S)
    {
        for (const FVoice& Voice : Voices)
        {
            double G = 0.0;
            if (Voice.Layer >= 0 && Voice.Layer < NL && Gain(World, Voice, Site.Listeners[S].At, G))
            {
                Intensity[Voice.Layer][S] += G * G;
                ++Out.Voices[S];
            }
        }
    });
    for (const FVoice& Voice : Voices)
    {
        if (Voice.Layer >= 0 && Voice.Layer < NL)
        {
            ++Out.Layers[Voice.Layer].Emitters;
        }
    }
    for (int32 S = 0; S < NS; ++S)
    {
        if (Out.Voices[S] > Out.MaxVoices)
        {
            Out.MaxVoices = Out.Voices[S];
            Out.MaxVoicesAt = Site.Listeners[S].At;
        }
    }
    Out.LevelDb.SetNum(NL);
    for (int32 L = 0; L < NL; ++L)
    {
        const FLayer& Layer = Options.Layers[L];
        FLayerHeard& H = Out.Layers[L];
        TArray<double> ZoneDb;
        Out.LevelDb[L].SetNum(NS);
        for (int32 S = 0; S < NS; ++S)
        {
            const double Db = ToDb(Intensity[L][S]);
            Out.LevelDb[L][S] = Db;
            if (Site.InZone[L][S])
            {
                ++H.ZoneListeners;
                ZoneDb.Add(Db);
                // A little slack for the program's integer scaling of intensities (1 part in 1000).
                const double Off = Db < Layer.MinDb - BandSlackDb ? Layer.MinDb - Db : Db > Layer.MaxDb + BandSlackDb ? Db - Layer.MaxDb : 0.0;
                H.Covered += Off == 0.0 ? 1 : 0;
                if (Off > H.WorstDb)
                {
                    H.WorstDb = Off;
                    H.WorstAt = Site.Listeners[S].At;
                }
            }
            else
            {
                H.LoudestLeakDb = FMath::Max(H.LoudestLeakDb, Db);
                H.Leaking += Db > Layer.QuietDb + BandSlackDb ? 1 : 0;
            }
        }
        if (ZoneDb.Num() > 0)
        {
            ZoneDb.Sort();
            H.MedianDb = ZoneDb[ZoneDb.Num() / 2];
        }
    }
    return Out;
}

TSharedPtr<FJsonObject> Judge(const FOptions& Options, const FHeard& Heard, int32& OutFailed)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    TArray<TSharedPtr<FJsonValue>> Rules, Layers;
    OutFailed = 0;
    auto Rule = [&](const FString& Name, bool bPass, const FString& Detail)
    {
        TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
        R->SetStringField(TEXT("rule"), Name);
        R->SetBoolField(TEXT("pass"), bPass);
        R->SetStringField(TEXT("detail"), Detail);
        Rules.Add(MakeShared<FJsonValueObject>(R));
        OutFailed += bPass ? 0 : 1;
    };
    int32 TotalListeners = Heard.Voices.Num();
    for (int32 L = 0; L < Options.Layers.Num(); ++L)
    {
        const FLayer& Layer = Options.Layers[L];
        const FLayerHeard& H = Heard.Layers[L];
        const double Share = H.ZoneListeners > 0 ? double(H.Covered) / H.ZoneListeners : 0.0;
        const int32 Outside = TotalListeners - H.ZoneListeners;
        Rule(FString::Printf(TEXT("coverage:%s"), *Layer.Name), H.ZoneListeners > 0 && Share >= Layer.Share,
             H.ZoneListeners == 0 ? FString::Printf(TEXT("no listener stands in %s's zone"), *Layer.Name)
                                  : FString::Printf(TEXT("%d of %d listeners in its zone (%.1f%%, wanted %.0f%%) hear %s within %.1f to %.1f dB (median %.1f dB) from %d emitters%s"),
                                                    H.Covered, H.ZoneListeners, 100.0 * Share, 100.0 * Layer.Share, *Layer.Name, Layer.MinDb, Layer.MaxDb, H.MedianDb, H.Emitters,
                                                    H.WorstDb > 0.0 ? *FString::Printf(TEXT("; worst %.1f dB out of the band at (%.0f, %.0f, %.0f)"), H.WorstDb, H.WorstAt.X, H.WorstAt.Y, H.WorstAt.Z) : TEXT("")));
        const double LeakShare = Outside > 0 ? double(H.Leaking) / Outside : 0.0;
        Rule(FString::Printf(TEXT("leakage:%s"), *Layer.Name), LeakShare <= 1.0 - Layer.Share,
             Outside == 0 ? FString::Printf(TEXT("%s's zone is every listener"), *Layer.Name)
                          : FString::Printf(TEXT("%d of %d listeners outside its zone hear %s above %.1f dB (%.1f%%, loudest %.1f dB)"), H.Leaking, Outside, *Layer.Name, Layer.QuietDb,
                                            100.0 * LeakShare, H.LoudestLeakDb));
        TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
        J->SetStringField(TEXT("name"), Layer.Name);
        J->SetNumberField(TEXT("emitters"), H.Emitters);
        J->SetNumberField(TEXT("zoneListeners"), H.ZoneListeners);
        J->SetNumberField(TEXT("covered"), H.Covered);
        J->SetNumberField(TEXT("leaking"), H.Leaking);
        J->SetNumberField(TEXT("medianDb"), H.MedianDb);
        J->SetNumberField(TEXT("loudestLeakDb"), H.LoudestLeakDb);
        Layers.Add(MakeShared<FJsonValueObject>(J));
    }
    Rule(TEXT("voices"), Heard.MaxVoices <= Options.VoiceBudget,
         FString::Printf(TEXT("at most %d emitters within reach of any listener (budget %d), at (%.0f, %.0f, %.0f)"), Heard.MaxVoices, Options.VoiceBudget, Heard.MaxVoicesAt.X,
                         Heard.MaxVoicesAt.Y, Heard.MaxVoicesAt.Z));
    Out->SetStringField(TEXT("verdict"), OutFailed == 0 ? TEXT("pass") : TEXT("fail"));
    Out->SetNumberField(TEXT("listeners"), TotalListeners);
    Out->SetNumberField(TEXT("maxVoices"), Heard.MaxVoices);
    Out->SetArrayField(TEXT("layers"), Layers);
    Out->SetArrayField(TEXT("rules"), Rules);
    return Out;
}
} // namespace McpSoundscape
