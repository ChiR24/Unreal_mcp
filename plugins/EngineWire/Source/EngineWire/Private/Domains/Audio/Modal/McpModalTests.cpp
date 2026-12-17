// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS

#include "Domains/Audio/Modal/McpModalFem.h"
#include "Domains/Audio/Modal/McpModalMeasure.h"
#include "Domains/Audio/Modal/McpModalSteps.h"
#include "Domains/Audio/Modal/McpModalSynth.h"
#include "Domains/Audio/Modal/McpModalVoxels.h"
#include "Engine/StaticMesh.h"
#include "DSP/Filter.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace McpModalTestCases
{
// Distinct frequencies, a square bar's bending pairs counted once.
TArray<double> Distinct(const McpModalFem::FResult& Result)
{
    TArray<double> Out;
    for (const McpModalFem::FMode& Mode : Result.Modes)
    {
        if (Out.Num() == 0 || Mode.Hz > Out.Last() * 1.005)
        {
            Out.Add(Mode.Hz);
        }
    }
    return Out;
}
} // namespace McpModalTestCases

// A free-free steel bar 1 m long, 2.5 cm square (length 40 times its depth, where Euler-Bernoulli holds to a few
// tenths of a percent): its first bending mode is 22.373 / (2 pi) sqrt(E I / (rho A)) / L^2, the next two at 2.757
// and 5.404 times that (beta L = 4.730, 7.853, 10.996), lowered slightly by shear and rotary inertia (Timoshenko).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpModalBeamTest, "EngineWire.Audio.Modal.Beam",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpModalBeamTest::RunTest(const FString& Parameters)
{
    McpModalFem::FVoxels Voxels;
    Voxels.X = 80;
    Voxels.Y = 2;
    Voxels.Z = 2;
    Voxels.SizeM = 1.0 / 80.0;
    Voxels.Solid.Init(true, Voxels.X * Voxels.Y * Voxels.Z);
    const McpModalFem::FMaterial* Steel = McpModalFem::FindMaterial(TEXT("steel"));
    McpModalFem::FResult Result;
    FString Error;
    if (!TestNotNull(TEXT("steel is in the table"), Steel) || !TestTrue(FString::Printf(TEXT("solves (%s)"), *Error), McpModalFem::Solve(Voxels, *Steel, 8, Result, Error)))
    {
        return false;
    }
    TestEqual(TEXT("six rigid modes"), Result.RigidModes, 6);
    TestTrue(FString::Printf(TEXT("residual %.2e"), Result.LargestResidual), Result.LargestResidual < 1e-4);
    TestTrue(TEXT("mass 4.875 kg"), FMath::IsNearlyEqual(Result.MassKg, 7800.0 * 0.025 * 0.025, 1e-6));
    const double Depth = 0.025, F1 = 22.373 / (2.0 * PI) * FMath::Sqrt(Steel->YoungPa * Depth * Depth / 12.0 / Steel->DensityKgM3);
    const TArray<double> Hz = McpModalTestCases::Distinct(Result);
    if (!TestTrue(TEXT("three bending frequencies"), Hz.Num() >= 3))
    {
        return false;
    }
    TestTrue(FString::Printf(TEXT("f1 %.1f Hz within 1%% of %.1f"), Hz[0], F1), FMath::Abs(Hz[0] / F1 - 1.0) < 0.01);
    TestTrue(FString::Printf(TEXT("f2/f1 %.3f within 1.5%% of 2.757"), Hz[1] / Hz[0]), FMath::Abs(Hz[1] / Hz[0] / 2.757 - 1.0) < 0.015);
    TestTrue(FString::Printf(TEXT("f3/f1 %.3f within 1.5%% of 5.404"), Hz[2] / Hz[0]), FMath::Abs(Hz[2] / Hz[0] / 5.404 - 1.0) < 0.015);
    return true;
}

// The engine's band pass, given the bandwidth calibrated for it, rings at the decay asked for, slow and fast.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpModalResonatorTest, "EngineWire.Audio.Modal.Resonator",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpModalResonatorTest::RunTest(const FString& Parameters)
{
    McpModalSynth::FBank Bank;
    Bank.SampleRate = 48000.0;
    Bank.ContactS = 0.0005;
    for (const double Hz : {180.0, 1000.0, 7300.0})
    {
        for (const double T60 : {0.08, 1.0, 4.0})
        {
            McpModalSynth::FTarget Target;
            Target.Hz = Hz;
            Target.T60 = T60;
            Target.DecayPerS = 6.907755278982137 / T60;
            Target.Amplitude = 1.0;
            Bank.Targets.Add(Target);
        }
    }
    FString Error;
    if (!TestTrue(FString::Printf(TEXT("calibrates (%s)"), *Error), McpModalSynth::Calibrate(Bank, &Error)))
    {
        return false;
    }
    for (int32 I = 0; I < Bank.Targets.Num(); ++I)
    {
        const McpModalSynth::FTarget& Target = Bank.Targets[I];
        const McpModalSynth::FResonator& Resonator = Bank.Resonators[I];
        // Play the pulse through the filter and its gain, and read the ring from the energy of two equal spans after it:
        // their ratio is the decay, and the first span's energy the amplitude.
        const int32 Half = FMath::RoundToInt(0.5 * Bank.ContactS * Bank.SampleRate);
        const int32 Length = FMath::Max(int32(Bank.SampleRate * FMath::Min(Target.T60 / 2.0, 1.0)), 4 * Half + 64);
        TArray<float> In, Out;
        In.Init(0.f, Length);
        Out.Init(0.f, Length);
        for (int32 N = 0; N < 2 * Half; ++N)
        {
            In[N] = N < Half ? float(N) / Half : 1.f - float(N - Half) / Half;
        }
        Audio::FBiquadFilter Filter;
        Filter.Init(float(Bank.SampleRate), 1, Audio::EBiquadFilter::Bandpass, Resonator.Hz, Resonator.Bandwidth, 0.f);
        Filter.ProcessAudio(In.GetData(), Length, Out.GetData());
        const int32 From = 2 * Half + 8, Span = (Length - From) / 2;
        double First = 0.0, Second = 0.0;
        for (int32 N = 0; N < Span; ++N)
        {
            First += FMath::Square(double(Out[From + N]) * Resonator.Gain);
            Second += FMath::Square(double(Out[From + Span + N]) * Resonator.Gain);
        }
        const double Decay = FMath::Loge(First / Second) / (2.0 * Span / Bank.SampleRate);
        double Weights = 0.0;
        for (int32 N = 0; N < Span; ++N)
        {
            Weights += FMath::Exp(-2.0 * Decay * (From + N) / Bank.SampleRate);
        }
        const double Start = FMath::Sqrt(2.0 * First / Weights);
        TestTrue(FString::Printf(TEXT("%.0f Hz T60 %.2f s: decay %.3f of the target"), Target.Hz, Target.T60, Decay / Target.DecayPerS),
                 FMath::Abs(Decay / Target.DecayPerS - 1.0) < 0.02);
        TestTrue(FString::Printf(TEXT("%.0f Hz T60 %.2f s: amplitude %.3f"), Target.Hz, Target.T60, Start), FMath::Abs(Start - 1.0) < 0.05);
    }
    return true;
}
// Damped sinusoids whose resonances overlap (1000 and 1006 Hz, each about 10 Hz wide) and one apart, read back from
// their sum: the joint fit parts them where one band at a time could not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpModalMeasureTest, "EngineWire.Audio.Modal.Measure",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpModalMeasureTest::RunTest(const FString& Parameters)
{
    const double Rate = 48000.0;
    const double Hz[3] = {1000.0, 1006.0, 2950.0}, Decay[3] = {31.0, 33.0, 9.0}, Amplitude[3] = {1.0, 0.4, 0.05}, Phase[3] = {0.3, 2.0, -1.1};
    TArray<float> Samples;
    Samples.SetNumZeroed(int32(Rate * 0.6));
    for (int32 N = 0; N < Samples.Num(); ++N)
    {
        double Value = 0.0;
        for (int32 M = 0; M < 3; ++M)
        {
            Value += Amplitude[M] * FMath::Exp(-Decay[M] * N / Rate) * FMath::Sin(2.0 * PI * Hz[M] * N / Rate + Phase[M]);
        }
        Samples[N] = float(Value);
    }
    TArray<McpModalSynth::FTarget> Targets;
    for (int32 M = 0; M < 3; ++M)
    {
        McpModalSynth::FTarget Target;
        Target.Hz = Hz[M] * 1.002; // expected a little off, as a model is
        Target.DecayPerS = Decay[M] * 1.2;
        Targets.Add(Target);
    }
    const McpModalMeasure::FReading Reading = McpModalMeasure::Measure(McpModalMeasure::FSpan{Samples, Samples.Num(), 0.0}, Rate, Targets);
    TestTrue(FString::Printf(TEXT("residual share %.2e"), Reading.ResidualShare), Reading.ResidualShare < 1e-8);
    for (int32 M = 0; M < 3; ++M)
    {
        const McpModalMeasure::FHeard& Heard = Reading.Modes[M];
        TestTrue(FString::Printf(TEXT("mode %d found"), M), Heard.bFound);
        TestTrue(FString::Printf(TEXT("mode %d at %.4f Hz"), M, Heard.Hz), FMath::Abs(Heard.Hz / Hz[M] - 1.0) < 1e-5);
        TestTrue(FString::Printf(TEXT("mode %d decay %.4f"), M, Heard.DecayPerS), FMath::Abs(Heard.DecayPerS / Decay[M] - 1.0) < 1e-3);
        TestTrue(FString::Printf(TEXT("mode %d amplitude %.5f"), M, Heard.Amplitude), FMath::Abs(Heard.Amplitude / Amplitude[M] - 1.0) < 1e-3);
    }
    return true;
}
// A plate so thin for its size that its snapped voxel edge would fill billions of voxels is refused before any is
// filled; the same cube at its own size still voxelizes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpModalThinPlateTest, "EngineWire.Audio.Modal.ThinPlate",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpModalThinPlateTest::RunTest(const FString& Parameters)
{
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("the engine's cube"), Cube))
    {
        return false;
    }
    McpModalVoxels::FShape Shape;
    FString Error;
    TestFalse(TEXT("a 100 x 100 x 0.001 cm plate is refused"), McpModalVoxels::Voxelize(Cube, FVector(1.0, 1.0, 1e-5), 2000, Shape, Error));
    TestTrue(TEXT("as too thin for its size: ") + Error, Error.Contains(TEXT("too thin")));
    Error.Reset();
    TestTrue(TEXT("the cube voxelizes: ") + Error, McpModalVoxels::Voxelize(Cube, FVector::OneVector, 2000, Shape, Error) && Shape.Voxels.Count() > 0);
    return true;
}

// A 1 x 1 x 2 cm box asked for 238 voxels never lands within the rounds (250 at 2 mm, 128 at 2.5 mm, 432 at 1.67 mm):
// corrected from the edge that counted the last 432, it ends near the budget, not at half of it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpModalVoxelBudgetTest, "EngineWire.Audio.Modal.VoxelBudget",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpModalVoxelBudgetTest::RunTest(const FString& Parameters)
{
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    McpModalVoxels::FShape Shape;
    FString Error;
    if (!TestNotNull(TEXT("the engine's cube"), Cube) || !TestTrue(TEXT("the box voxelizes: ") + Error, McpModalVoxels::Voxelize(Cube, FVector(0.01, 0.01, 0.02), 238, Shape, Error)))
    {
        return false;
    }
    const int32 Count = Shape.Voxels.Count() + Shape.Dropped;
    TestTrue(FString::Printf(TEXT("%d voxels, within 0.8 to 1.3 of the 238 asked"), Count), Count >= 0.8 * 238 && Count <= 1.3 * 238);
    return true;
}

#if MCP_HAS_MODAL_GRAPH
// A bank that rings 10 s is played for all of it: its spectrum is read from the first 4.05 s and its fit and headroom
// from the whole sound, so a burst at 9 s fails the headroom rule.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpModalWholeSoundTest, "EngineWire.Audio.Modal.WholeSound",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpModalWholeSoundTest::RunTest(const FString& Parameters)
{
    using namespace McpModalSteps;
    FDerived Derived;
    Derived.Bank.Seconds = 10.0;
    TestTrue(TEXT("played for all it rings and 50 ms"), FMath::IsNearlyEqual(PlayedSeconds(Derived.Bank), 10.05));
    TArray<float> Samples;
    Samples.SetNumZeroed(FMath::CeilToInt32(PlayedSeconds(Derived.Bank) * RenderRate));
    Samples[0] = 0.5f;                             // the strike, at -6 dBFS
    Samples[int32(9.0 * RenderRate)] = 1.0f;       // a burst at 9 s, at full scale
    TestEqual(TEXT("its spectrum read from the first 4.05 s"), MeasuredSpan(Derived.Bank, Samples).SpectrumFrames, FMath::CeilToInt32((4.0 + 0.05) * RenderRate));
    TestEqual(TEXT("its fit judged to the end"), MeasuredSpan(Derived.Bank, Samples).Samples.Num(), Samples.Num());
    const FJudged Judged = Judge(Derived, Samples);
    bool bHeadroom = true;
    for (const TSharedPtr<FJsonValue>& Rule : Judged.Rules)
    {
        const TSharedPtr<FJsonObject> Each = Rule->AsObject();
        bHeadroom = Each->GetStringField(TEXT("rule")) == TEXT("headroom") ? Each->GetBoolField(TEXT("pass")) : bHeadroom;
    }
    TestTrue(FString::Printf(TEXT("the burst is heard: peak %.1f dBFS"), Judged.PeakDb), Judged.PeakDb > -0.1);
    TestFalse(TEXT("and fails the headroom rule"), bHeadroom);
    return true;
}
#endif

// A strike point so far off that every squared distance to the body overflows still strikes a surface node.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpModalFarStrikeTest, "EngineWire.Audio.Modal.FarStrike",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpModalFarStrikeTest::RunTest(const FString& Parameters)
{
    McpModalVoxels::FShape Shape;
    McpModalFem::FVoxels& Voxels = Shape.Voxels;
    Voxels.X = 16;
    Voxels.Y = 2;
    Voxels.Z = 2;
    Voxels.SizeM = 0.0125;
    Voxels.Solid.Init(true, Voxels.X * Voxels.Y * Voxels.Z);
    const McpModalFem::FMaterial* Steel = McpModalFem::FindMaterial(TEXT("steel"));
    McpModalFem::FResult Fem;
    FString Error;
    if (!TestNotNull(TEXT("steel is in the table"), Steel) || !TestTrue(FString::Printf(TEXT("solves (%s)"), *Error), McpModalFem::Solve(Voxels, *Steel, 4, Fem, Error)))
    {
        return false;
    }
    McpModalSynth::FStrike Strike;
    Strike.PointCm = FVector(1e300, 0.0, 0.0);
    McpModalSynth::FBank Bank;
    TestTrue(TEXT("modelled: ") + Error, McpModalSynth::Model(Shape, Fem, *Steel, Strike, 1.0, 48000.0, Bank, Error));
    TestTrue(TEXT("a surface node struck"), Fem.Nodes.IsValidIndex(Bank.StrikeNode));
    return true;
}
#endif

#endif
