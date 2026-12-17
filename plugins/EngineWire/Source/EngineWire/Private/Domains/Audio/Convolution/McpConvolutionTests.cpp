// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_SUBMIX_CONVOLUTION_REVERB

#include "Domains/Audio/Convolution/McpConvolutionPlay.h"
#include "Domains/Audio/Convolution/McpConvolutionRoute.h"
#include "Domains/Audio/Convolution/McpConvolutionSynth.h"
#include "EffectConvolutionReverb.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "SubmixEffects/SubmixEffectConvolutionReverb.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace McpConvolutionTestCases
{
// A closed box room [0, Size] traced exactly: every wall surface 0.
McpAcousticTrace::FTrace BoxRoom(const FVector& Size)
{
    return [Size](const FVector& From, const FVector& Direction, double MaxDistance, McpAcousticTrace::FHit& Out)
    {
        double Best = MaxDistance;
        int32 Axis = INDEX_NONE;
        for (int32 A = 0; A < 3; ++A)
        {
            const double T = FMath::Abs(Direction[A]) < 1e-12 ? MaxDistance : ((Direction[A] > 0.0 ? Size[A] : 0.0) - From[A]) / Direction[A];
            if (T > 1e-6 && T < Best)
            {
                Best = T;
                Axis = A;
            }
        }
        if (Axis == INDEX_NONE)
        {
            return false;
        }
        Out.Distance = Best;
        Out.Normal = FVector::ZeroVector;
        Out.Normal[Axis] = Direction[Axis] > 0.0 ? -1.0 : 1.0;
        Out.Surface = 0;
        return true;
    };
}
} // namespace McpConvolutionTestCases

// Named below EngineWire.Audio.Convolution, not as it: the automation tree runs no test named like a group of others.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpConvolutionTest, "EngineWire.Audio.Convolution.Room", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A 6 x 5 x 3 m room traced, its impulse response synthesized: every band's decay, its level and its first reflection
// as traced; then the same response played through the engine's own Convolution Reverb submix effect, unchanged.
bool FMcpConvolutionTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpAcoustic::FSurface Wall;
    Wall.Name = TEXT("test");
    const double Absorption[McpAcoustic::Bands] = {0.10, 0.12, 0.15, 0.20, 0.25, 0.30};
    for (int32 Band = 0; Band < McpAcoustic::Bands; ++Band)
    {
        Wall.Absorption[Band] = Absorption[Band];
    }
    Wall.Scattering = 0.5;
    McpAcousticTrace::FSettings Settings;
    Settings.Rays = 6000;
    Settings.MaxSeconds = 3.0;
    const TArray<McpAcousticTrace::FResponse> Responses = McpAcousticTrace::Run({Wall}, McpConvolutionTestCases::BoxRoom(FVector(600.0, 500.0, 300.0)),
                                                                              FVector(200.0, 150.0, 120.0), {FVector(420.0, 330.0, 170.0), FVector(450.0, 120.0, 150.0)}, Settings);
    McpConvolutionSynth::FSettings Synth;
    Synth.VolumeM3 = 90.0;
    Synth.MaxSeconds = 3.0;
    const McpConvolutionSynth::FImpulse Impulse = McpConvolutionSynth::Synthesize(Responses[0], Responses, Synth);
    const McpConvolutionPlay::FMeasure Traced = McpConvolutionPlay::MeasureTraced(Responses);
    const McpConvolutionPlay::FMeasure Made = McpConvolutionPlay::Measure(Impulse.Left, Impulse.Right, Impulse.SampleRate);
    for (int32 Band = 0; Band < McpAcoustic::Bands; ++Band)
    {
        TestTrue(FString::Printf(TEXT("%.0f Hz T30 %.2f s, traced %.2f s"), McpAcoustic::BandHz[Band], Made.T30[Band], Traced.T30[Band]),
                 Traced.bT30[Band] && FMath::Abs(Made.T30[Band] - Traced.T30[Band]) <= 0.05 * Traced.T30[Band]);
        TestTrue(FString::Printf(TEXT("%.0f Hz C80 %.1f dB, traced %.1f dB"), McpAcoustic::BandHz[Band], Made.C80[Band], Traced.C80[Band]),
                 FMath::Abs(Made.C80[Band] - Traced.C80[Band]) <= 1.0);
    }
    TestEqual(TEXT("level as traced"), Made.LevelDb, Traced.LevelDb, 0.5);
    TestEqual(TEXT("first reflection as traced"), Made.OnsetMs, Traced.OnsetMs, 1.0);
    TestTrue(FString::Printf(TEXT("the two ears decorrelate (IACC %.2f)"), Made.Iacc), Made.Iacc < 0.9);

    UAudioImpulseResponse* Ir = NewObject<UAudioImpulseResponse>(GetTransientPackage());
    Ir->NumChannels = 2;
    Ir->SampleRate = int32(Impulse.SampleRate);
    Ir->bTrueStereo = true;
    Ir->NormalizationVolumeDb = 0.0f;
    for (int32 I = 0; I < Impulse.Left.Num(); ++I)
    {
        Ir->ImpulseResponse.Add(Impulse.Left[I]);
        Ir->ImpulseResponse.Add(Impulse.Right[I]);
    }
    USubmixEffectConvolutionReverbPreset* Preset = NewObject<USubmixEffectConvolutionReverbPreset>(GetTransientPackage());
    FSubmixEffectConvolutionReverbSettings Reverb = Preset->Settings;
    Reverb.WetVolumeDb = 0.0f;
    Reverb.DryVolumeDb = -96.0f;
    Preset->SetSettings(Reverb);
    Preset->SetImpulseResponse(Ir);
    TArray<float> Left, Right;
    double SampleRate = 0.0;
    FString Error;
    const bool bPlayed = McpConvolutionPlay::Play(*Preset, Left, Right, SampleRate, Error);
    TestTrue(TEXT("the engine plays it: ") + Error, bPlayed);
    const McpConvolutionPlay::FMeasure Played = McpConvolutionPlay::Measure(Left, Right, SampleRate);
    for (int32 Band = 0; Band < McpAcoustic::Bands; ++Band)
    {
        TestTrue(FString::Printf(TEXT("played %.0f Hz T30 %.2f s, made %.2f s"), McpAcoustic::BandHz[Band], Played.T30[Band], Made.T30[Band]),
                 FMath::Abs(Played.T30[Band] - Made.T30[Band]) <= 0.03 * Made.T30[Band]);
    }
    AddInfo(FString::Printf(TEXT("the engine's convolution plays %.2f dB against the response's own %.2f dB"), Played.LevelDb, Made.LevelDb));
    TestTrue(TEXT("played onset as made"), FMath::Abs(Played.OnsetMs - Made.OnsetMs) <= 1.0);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpConvolutionBandEdgesTest, "EngineWire.Audio.Convolution.BandEdges", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A unit Dirac carries one in every band wherever it falls, at the response's first sample as in its middle: the
// bands' zero-phase tails before the start and after the end are counted in the first and last bins, not dropped; a
// whole number of bins gets no empty one after them; and the smear keeps a curve's energy at its edges too.
bool FMcpConvolutionBandEdgesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    for (const int32 At : {0, 1024, 2047})
    {
        TArray<float> Left, Right;
        Left.SetNumZeroed(2048);
        Right.SetNumZeroed(2048);
        Left[At] = 1.0f;
        TArray<McpAcoustic::FBands> CurveLeft, CurveRight;
        McpConvolutionSynth::BandCurves(Left, Right, 48000.0, 48, CurveLeft, CurveRight);
        TestEqual(TEXT("2048 samples in 48-sample bins: 43 bins"), CurveLeft.Num(), 43);
        for (int32 Band = 0; Band < McpAcoustic::Bands; ++Band)
        {
            double Total = 0.0;
            for (const McpAcoustic::FBands& Bin : CurveLeft)
            {
                Total += Bin.V[Band];
            }
            TestEqual(FString::Printf(TEXT("a Dirac at sample %d carries one in band %d"), At, Band), Total, 1.0, 0.01);
        }
    }
    TArray<McpAcoustic::FBands> Curve;
    Curve.SetNum(40);
    Curve[0] = McpAcoustic::FBands::All(1.0);
    Curve[39] = McpAcoustic::FBands::All(1.0);
    McpConvolutionSynth::BandSmear(Curve, 48000.0, 48);
    double Kept = 0.0;
    for (const McpAcoustic::FBands& Bin : Curve)
    {
        Kept += Bin.V[0];
    }
    TestEqual(TEXT("the smear keeps the energy of the first and last bins"), Kept, 2.0, 1e-6);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpConvolutionBudgetTest, "EngineWire.Audio.Convolution.Budget", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// An audit plays an impulse response of up to 8 s at 48 kHz; a longer one is named past the budget, never cut short.
bool FMcpConvolutionBudgetTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UAudioImpulseResponse* Ir = NewObject<UAudioImpulseResponse>(GetTransientPackage());
    USubmixEffectConvolutionReverbPreset* Preset = NewObject<USubmixEffectConvolutionReverbPreset>(GetTransientPackage());
    Ir->NumChannels = 2;
    Ir->SampleRate = 48000;
    Ir->ImpulseResponse.SetNumZeroed(2 * McpConvolutionRoute::MaxPlayFrames);
    Preset->SetImpulseResponse(Ir);
    McpConvolutionRoute::FRoute Route;
    Route.Preset = Preset;
    TestTrue(TEXT("8 s at 48 kHz is played"), McpConvolutionRoute::PastBudget(Route).IsEmpty());
    Ir->ImpulseResponse.SetNumZeroed(2 * (McpConvolutionRoute::MaxPlayFrames + 48000));
    TestTrue(TEXT("9 s is past the budget"), McpConvolutionRoute::PastBudget(Route).Contains(TEXT("past the")));
    return true;
}
#endif

#endif
