// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AudioAuthoring/McpLoudness.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLoudnessTest, "EngineWire.Audio.Loudness",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
struct FLoudnessPart
{
    double Db;      // the sine's peak level in dBFS
    double Seconds;
};

// A 1 kHz sine in parts, the same on every channel.
TArray<float> LoudnessSine(int32 Channels, int32 Rate, const TArray<FLoudnessPart>& Parts)
{
    TArray<float> Out;
    double Seconds = 0.0;
    for (const FLoudnessPart& Part : Parts)
    {
        Seconds += Part.Seconds;
    }
    Out.Reserve(int32(Seconds * Rate) * Channels);
    int64 Sample = 0;
    for (const FLoudnessPart& Part : Parts)
    {
        const double Amplitude = FMath::Pow(10.0, Part.Db / 20.0);
        for (int64 Frame = 0; Frame < int64(Part.Seconds * Rate); ++Frame, ++Sample)
        {
            const float Value = float(Amplitude * FMath::Sin(2.0 * DOUBLE_PI * 1000.0 * Sample / Rate));
            for (int32 Channel = 0; Channel < Channels; ++Channel)
            {
                Out.Add(Value);
            }
        }
    }
    return Out;
}

double LoudnessOrSilence(const TOptional<double>& Value)
{
    return Value.IsSet() ? Value.GetValue() : -1000.0;
}
} // namespace

// Known answers of EBU Tech 3341: a stereo 1 kHz sine at -23 dBFS reads -23 LUFS at 48 and 44.1 kHz, -33 dBFS reads -33
// (steady sines shortened to 5 s, which read the same as 20); the -36 dBFS parts around a -23 dBFS one fall under the
// relative gate (at the test's own 10, 60 and 10 s: the blocks straddling each step stay above the gate, so 2, 10 and 2 s
// read -23.12); a mono sine counts one channel (3 LU under stereo); silence and 300 ms have no loudness.
bool FMcpLoudnessTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using McpLoudness::Integrated;
    TestEqual(TEXT("stereo -23 dBFS at 48 kHz"), LoudnessOrSilence(Integrated(LoudnessSine(2, 48000, {{-23.0, 5.0}}), 2, 48000)), -23.0, 0.1);
    TestEqual(TEXT("stereo -33 dBFS"), LoudnessOrSilence(Integrated(LoudnessSine(2, 48000, {{-33.0, 5.0}}), 2, 48000)), -33.0, 0.1);
    TestEqual(TEXT("stereo -23 dBFS at 44.1 kHz"), LoudnessOrSilence(Integrated(LoudnessSine(2, 44100, {{-23.0, 5.0}}), 2, 44100)), -23.0, 0.1);
    TestEqual(TEXT("quiet parts fall under the relative gate"),
              LoudnessOrSilence(Integrated(LoudnessSine(2, 48000, {{-36.0, 10.0}, {-23.0, 60.0}, {-36.0, 10.0}}), 2, 48000)), -23.0, 0.1);
    TestEqual(TEXT("mono counts one channel"), LoudnessOrSilence(Integrated(LoudnessSine(1, 48000, {{-23.0, 5.0}}), 1, 48000)), -26.0, 0.1);
    TArray<float> Silence;
    Silence.Init(0.f, 2 * 48000 * 2);
    TestFalse(TEXT("silence has no loudness"), Integrated(Silence, 2, 48000).IsSet());
    TestFalse(TEXT("300 ms is under one block"), Integrated(LoudnessSine(2, 48000, {{-23.0, 0.3}}), 2, 48000).IsSet());
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLoudnessPeakRangeTest, "EngineWire.Audio.LoudnessPeakRange",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers. EBU Tech 3342 loudness range: a stereo 1 kHz sine at -20 dBFS for 20 s then -30 dBFS for 20 s reads
// 10 LU (+-1), -20 then -15 reads 5 LU. True peak (BS.1770-4 Annex 2): a sine at a quarter of the sample rate with a
// 45 degree phase has samples at +-0.707 (-3 dBFS) yet peaks at 0 dBTP between them; a 1 kHz sine at -6 dBFS peaks at
// -6 dBTP. A sine driven 6 dB past full scale and clamped has flat tops (clipped runs); one at -1 dBFS has none.
bool FMcpLoudnessPeakRangeTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const TOptional<double> Ten = McpLoudness::Range(LoudnessSine(2, 48000, {{-20.0, 20.0}, {-30.0, 20.0}}), 2, 48000);
    TestEqual(TEXT("-20 then -30 dBFS: 10 LU"), Ten.IsSet() ? Ten.GetValue() : -1.0, 10.0, 1.0);
    const TOptional<double> Five = McpLoudness::Range(LoudnessSine(2, 48000, {{-20.0, 20.0}, {-15.0, 20.0}}), 2, 48000);
    TestEqual(TEXT("-20 then -15 dBFS: 5 LU"), Five.IsSet() ? Five.GetValue() : -1.0, 5.0, 1.0);

    TArray<float> Quarter;
    for (int32 Frame = 0; Frame < 48000; ++Frame)
    {
        Quarter.Add(float(FMath::Sin(DOUBLE_PI / 2.0 * Frame + DOUBLE_PI / 4.0)));
    }
    const double SamplePeak = 20.0 * FMath::LogX(10.0, double(FMath::Abs(Quarter[0])));
    TestEqual(TEXT("quarter-rate sine: samples at -3 dBFS"), SamplePeak, -3.01, 0.05);
    TestEqual(TEXT("but its true peak is 0 dBTP"), 20.0 * FMath::LogX(10.0, McpLoudness::TruePeak(Quarter, 1, 48000)), 0.0, 0.5);
    TestEqual(TEXT("1 kHz at -6 dBFS peaks at -6 dBTP"),
              20.0 * FMath::LogX(10.0, McpLoudness::TruePeak(LoudnessSine(2, 48000, {{-6.0, 1.0}}), 2, 48000)), -6.0, 0.1);

    TArray<float> Driven = LoudnessSine(1, 48000, {{6.0, 1.0}});
    for (float& Sample : Driven)
    {
        Sample = FMath::Clamp(Sample, -1.f, 1.f);
    }
    TestTrue(TEXT("a clamped sine has clipped runs"), McpLoudness::ClippedRuns(Driven, 1) > 0);
    TestEqual(TEXT("a sine at -1 dBFS has none"), McpLoudness::ClippedRuns(LoudnessSine(1, 48000, {{-1.0, 1.0}}), 1), 0);
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
