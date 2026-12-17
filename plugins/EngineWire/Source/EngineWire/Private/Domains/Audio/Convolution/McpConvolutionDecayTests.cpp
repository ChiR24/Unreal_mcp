// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_SUBMIX_CONVOLUTION_REVERB

#include "Domains/Audio/Convolution/McpConvolutionPlay.h"
#include "Domains/Audio/Convolution/McpConvolutionSynth.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace McpConvolutionDecayCases
{
const double T30[McpAcoustic::Bands] = {2.5, 2.3, 1.9, 1.2, 1.05, 0.9};

// A plaster room with an absorbent floor and ceiling as a tracing reads it: long low and mid decays whose late tail few
// rays carry, so its single bins scatter about the decay (a Poisson count of deposits a bin at each of three
// receivers, 30 at first, falling with a 0.18 s time constant to 0.15; every band carried by the same rays), six image
// sources early. Deposits from GapFrom to GapTo s after the direct sound arrive at GapTo instead, in one bin: a gap
// in the decay and a late arrival after it, as rays on a long path that keeps its energy bring.
TArray<McpAcousticTrace::FResponse> SparseRoom(double GapFrom, double GapTo)
{
    FRandomStream Random(11);
    TArray<McpAcousticTrace::FResponse> Responses;
    for (int32 Receiver = 0; Receiver < 3; ++Receiver)
    {
        McpAcousticTrace::FResponse& Response = Responses.AddDefaulted_GetRef();
        Response.DirectSeconds = 0.004 + 0.001 * Receiver;
        Response.DirectAtMetre = 1.0;
        Response.Late.SetNum(4000);
        Response.LateLeft.SetNum(4000);
        McpAcoustic::FBands Held;
        for (int32 Bin = 0; Bin < Response.Late.Num(); ++Bin)
        {
            const double Since = Bin * Response.BinSeconds - Response.DirectSeconds;
            const double Rays = FMath::Max(30.0 * FMath::Exp(-Since / 0.18), 0.15);
            int32 Count = 0; // Poisson (Knuth): uniforms multiplied until the product falls to exp(-Rays)
            for (double Product = Random.FRand(); Product > FMath::Exp(-Rays); Product *= Random.FRand())
            {
                ++Count;
            }
            const bool bHeld = Since >= GapFrom && Since < GapTo;
            for (int32 Deposit = 0; Deposit < Count && Since >= 0.003; ++Deposit)
            {
                const bool bLeft = Random.FRand() < 0.5f;
                for (int32 Band = 0; Band < McpAcoustic::Bands; ++Band)
                {
                    const double Energy = 0.005 * FMath::Exp(-13.8155 * Since / T30[Band]) / Rays;
                    Held[Band] += bHeld ? Energy : 0.0;
                    Response.Late[Bin][Band] += bHeld ? 0.0 : Energy;
                    Response.LateLeft[Bin][Band] += bLeft && !bHeld ? Energy : 0.0;
                }
            }
            for (int32 Band = 0; Band < McpAcoustic::Bands && Since >= GapTo && Held.Max() > 0.0; ++Band)
            {
                Response.Late[Bin][Band] += Held[Band];
                Response.LateLeft[Bin][Band] += 0.5 * Held[Band];
            }
            Held = Since >= GapTo ? McpAcoustic::FBands() : Held;
        }
    }
    const double Early[6][3] = {{2.0, 0.06, 0.3}, {4.0, 0.05, -0.8}, {7.0, 0.04, 0.9}, {9.0, 0.03, -0.2}, {13.0, 0.025, 0.6}, {17.0, 0.02, -0.5}};
    for (const double (&Image)[3] : Early)
    {
        McpAcousticTrace::FReflection& Reflection = Responses[0].Images.AddDefaulted_GetRef();
        Reflection.Seconds = Responses[0].DirectSeconds + Image[0] / 1000.0;
        Reflection.Energy = McpAcoustic::FBands::All(Image[1]);
        Reflection.Order = 1;
        Reflection.Arrival = FVector(FMath::Sqrt(1.0 - Image[2] * Image[2]), Image[2], 0.0);
    }
    return Responses;
}

// The room's impulse response, measured as the audit measures what the engine plays, held to the bake's rules: T30
// and EDT within 5% in every band, the level within 1 dB, the onset within 2 ms; and its Schroeder curve, which those
// are read from, within MaxOffDb of the traced one down to -35 dB in every band.
void HoldsTheRules(FAutomationTestBase& Test, const TArray<McpAcousticTrace::FResponse>& Responses, double MaxOffDb)
{
    McpConvolutionSynth::FSettings Synth;
    Synth.VolumeM3 = 87.0;
    Synth.MaxSeconds = 1.2 * T30[0] + 0.2; // as the bake sets it from the room's longest T30
    const McpConvolutionSynth::FImpulse Impulse = McpConvolutionSynth::Synthesize(Responses[0], Responses, Synth);
    const McpConvolutionPlay::FMeasure Traced = McpConvolutionPlay::MeasureTraced(Responses);
    const McpConvolutionPlay::FMeasure Made = McpConvolutionPlay::Measure(Impulse.Left, Impulse.Right, Impulse.SampleRate);
    for (int32 Band = 0; Band < McpAcoustic::Bands; ++Band)
    {
        const double Hz = McpAcoustic::BandHz[Band];
        Test.TestTrue(FString::Printf(TEXT("%.0f Hz T30 %.2f s, traced %.2f s (both measured)"), Hz, Made.T30[Band], Traced.T30[Band]),
                      Traced.bT30[Band] && Made.bT30[Band] && FMath::Abs(Made.T30[Band] - Traced.T30[Band]) <= 0.05 * Traced.T30[Band]);
        Test.TestTrue(FString::Printf(TEXT("%.0f Hz EDT %.2f s, traced %.2f s"), Hz, Made.Edt[Band], Traced.Edt[Band]),
                      FMath::Abs(Made.Edt[Band] - Traced.Edt[Band]) <= 0.05 * Traced.Edt[Band]);
        double Off = 0.0;
        for (int32 Bin = 0; Bin < Traced.Decay[Band].Num() && Bin < Made.Decay[Band].Num() && Traced.Decay[Band][Bin] >= -35.0; ++Bin)
        {
            Off = FMath::Max(Off, FMath::Abs(Made.Decay[Band][Bin] - Traced.Decay[Band][Bin]));
        }
        Test.TestTrue(FString::Printf(TEXT("%.0f Hz Schroeder curve within %.2f dB of the traced one down to -35 dB"), Hz, Off), Off <= MaxOffDb);
    }
    Test.TestTrue(FString::Printf(TEXT("level %.2f dB, traced %.2f dB"), Made.LevelDb, Traced.LevelDb), FMath::Abs(Made.LevelDb - Traced.LevelDb) <= 1.0);
    Test.TestTrue(FString::Printf(TEXT("onset %.1f ms, traced %.1f ms"), Made.OnsetMs, Traced.OnsetMs), FMath::Abs(Made.OnsetMs - Traced.OnsetMs) <= 2.0);
}

// One band's energy per 1 ms bin decaying with T60 s, what fell from GapFrom to GapTo bins arriving at GapTo, the
// rest from GapTo on times Lift; as measured (Decay: its Schroeder curve).
McpConvolutionPlay::FMeasure Decaying(double T60, int32 GapFrom, int32 GapTo, double Lift)
{
    TArray<double> Energy;
    Energy.SetNumZeroed(3000);
    double Held = 0.0;
    for (int32 Bin = 0; Bin < Energy.Num(); ++Bin)
    {
        const double Value = FMath::Exp(-13.8155 * Bin * 0.001 / T60);
        Held += Bin >= GapFrom && Bin < GapTo ? Value : 0.0;
        Energy[Bin] = Bin < GapFrom ? Value : Bin < GapTo ? 0.0 : Lift * (Value + (Bin == GapTo ? Held : 0.0));
    }
    McpConvolutionPlay::FMeasure Out;
    for (int32 Band = 0; Band < McpAcoustic::Bands; ++Band)
    {
        Out.Decay[Band] = McpAcousticTrace::Schroeder(Energy);
        Out.T30[Band] = McpAcousticTrace::DecayTime(Out.Decay[Band], 0.001, -5.0, -35.0).Get(0.0);
    }
    return Out;
}
} // namespace McpConvolutionDecayCases

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpConvolutionLongDecayTest, "EngineWire.Audio.Convolution.LongDecay", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The sparse room (T30 2.5 s at 125 Hz, 1.9 s at 500 Hz) holds the bake's rules. A noise band weighted by its scattered
// bins one by one was modulated into the band above, whose T30 then read the slower band's decay (9% long at 1 kHz).
bool FMcpConvolutionLongDecayTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpConvolutionDecayCases::HoldsTheRules(*this, McpConvolutionDecayCases::SparseRoom(0.0, 0.0), 1.0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpConvolutionLateArrivalTest, "EngineWire.Audio.Convolution.LateArrival", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The sparse room with nothing traced from 0.9 to 1.1 s and all of it arriving at 1.1 s holds the bake's rules, its
// Schroeder curve within 1.5 dB of the traced one. Weights averaged over 5% of the time either side filled the gap
// from the late arrival: the curve stood 4 dB over the traced one there and T30 read 6% long at 500 Hz.
bool FMcpConvolutionLateArrivalTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpConvolutionDecayCases::HoldsTheRules(*this, McpConvolutionDecayCases::SparseRoom(0.9, 1.1), 1.5);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpConvolutionDecaySpanTest, "EngineWire.Audio.Convolution.DecaySpan", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A room decay (T60 2 s) that levels off at -35.01 dB for 200 ms, a gap before a late arrival. A played decay 0.05 dB
// higher from the arrival on reads its own T30 8% long, though it decays alike; read over the room's span (T30Over,
// as the audit reads it) it is within 0.5%. A played decay 10% slower reads 10% long either way.
bool FMcpConvolutionDecaySpanTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using McpConvolutionDecayCases::Decaying;
    const McpConvolutionPlay::FMeasure Room = Decaying(2.0, 1167, 1367, 1.0), Higher = Decaying(2.0, 1167, 1367, 1.012), Slower = Decaying(2.2, 1167, 1367, 1.0);
    const McpAcoustic::FBands AlikeOver = McpConvolutionPlay::T30Over(Higher, Room), SlowerOver = McpConvolutionPlay::T30Over(Slower, Room);
    TestTrue(FString::Printf(TEXT("the room reads T30 %.3f s"), Room.T30[2]), FMath::Abs(Room.T30[2] - 2.0) <= 0.01);
    TestTrue(FString::Printf(TEXT("the decay 0.05 dB higher reads its own T30 %.3f s"), Higher.T30[2]), Higher.T30[2] >= 1.05 * Room.T30[2]);
    TestTrue(FString::Printf(TEXT("and %.3f s over the room's span"), AlikeOver[2]), FMath::Abs(AlikeOver[2] - Room.T30[2]) <= 0.005 * Room.T30[2]);
    TestTrue(FString::Printf(TEXT("the slower decay reads %.3f s over the room's span"), SlowerOver[2]), SlowerOver[2] >= 1.08 * Room.T30[2]);
    return true;
}
#endif

#endif
