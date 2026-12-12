// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Convolution/McpConvolutionPlay.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace McpConvolutionDecayCases
{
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
