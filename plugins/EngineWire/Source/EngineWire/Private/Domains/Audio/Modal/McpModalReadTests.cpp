// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS

#include "Domains/Audio/Modal/McpModalMeasure.h"
#include "Domains/Audio/Modal/McpModalSteps.h"
#include "Domains/Audio/Modal/McpModalSynth.h"
#include "Dom/JsonObject.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/PathGate/McpPathGateFixture.h"

namespace McpModalReadTestCases
{
// Damped sinusoids at Rate: each {Hz, decay per s, amplitude}, from the first sample.
TArray<float> Ring(int32 Frames, double Rate, TArrayView<const FVector3d> Modes)
{
    TArray<float> Out;
    Out.SetNumZeroed(Frames);
    for (int32 N = 0; N < Frames; ++N)
    {
        double Value = 0.0;
        for (const FVector3d& Mode : Modes)
        {
            Value += Mode.Z * FMath::Exp(-Mode.Y * N / Rate) * FMath::Sin(2.0 * PI * Mode.X * N / Rate + 0.4);
        }
        Out[N] = float(Value);
    }
    return Out;
}

TArray<McpModalSynth::FTarget> Targets(TArrayView<const FVector3d> Modes)
{
    TArray<McpModalSynth::FTarget> Out;
    for (const FVector3d& Mode : Modes)
    {
        McpModalSynth::FTarget Target;
        Target.Hz = Mode.X;
        Target.DecayPerS = Mode.Y;
        Out.Add(Target);
    }
    return Out;
}

TSharedPtr<FJsonObject> Vector(double X, double Y, double Z)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetNumberField(TEXT("x"), X);
    Out->SetNumberField(TEXT("y"), Y);
    Out->SetNumberField(TEXT("z"), Z);
    return Out;
}

// The engine's 1 m cube by meshPath, with Fill's fields.
bool Read(TFunctionRef<void(FJsonObject&)> Fill, McpModalSteps::FInputs& Out, FString& OutError, FString& OutCode)
{
    TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("meshPath"), TEXT("/Engine/BasicShapes/Cube.Cube"));
    Fill(*Payload);
    return McpModalSteps::ReadInputs(nullptr, Payload, Out, OutError, OutCode);
}
} // namespace McpModalReadTestCases

// The fitted modes are judged to the end of the render: a tone that starts after the fitted window is unexplained
// sound, and the fit starts after a long contact pulse rather than inside it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpModalLateRingTest, "EngineWire.Audio.Modal.LateRing",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpModalLateRingTest::RunTest(const FString& Parameters)
{
    using namespace McpModalReadTestCases;
    const double Rate = 48000.0;
    const FVector3d Mode(1000.0, 5.0, 1.0);
    TArray<float> Samples = Ring(int32(0.6 * Rate), Rate, MakeArrayView(&Mode, 1));
    McpModalMeasure::FReading Clean = McpModalMeasure::Measure(McpModalMeasure::FSpan{Samples, Samples.Num(), 0.0}, Rate, Targets(MakeArrayView(&Mode, 1)));
    TestTrue(FString::Printf(TEXT("the mode alone is explained: %.2e left"), Clean.ResidualShare), Clean.Unread.IsEmpty() && Clean.ResidualShare < 1e-6);
    for (int32 N = int32(0.45 * Rate); N < Samples.Num(); ++N)
    {
        Samples[N] += float(0.5 * FMath::Sin(2.0 * PI * 3000.0 * N / Rate));
    }
    const McpModalMeasure::FReading Late = McpModalMeasure::Measure(McpModalMeasure::FSpan{Samples, Samples.Num(), 0.0}, Rate, Targets(MakeArrayView(&Mode, 1)));
    TestTrue(TEXT("the late tone is past the fitted window"), Late.FitFromS + Late.FitSeconds < 0.45);
    TestTrue(FString::Printf(TEXT("and is heard as unexplained: %.3f of the sound"), Late.ResidualShare), Late.ResidualShare > 0.1);
    TestTrue(FString::Printf(TEXT("over the whole %.3f s past the start"), Late.ResidualSeconds), FMath::IsNearlyEqual(Late.ResidualSeconds, 0.6 - Late.FitFromS, 1e-6));

    // A 20 ms contact (960 frames) in a render of 4096 frames: the fit starts past it.
    TArray<float> Struck = Ring(4096, Rate, MakeArrayView(&Mode, 1));
    for (int32 N = 0; N < 960; ++N)
    {
        Struck[N] += float(3.0 * (N < 480 ? N / 480.0 : (960 - N) / 480.0));
    }
    const McpModalMeasure::FReading Read = McpModalMeasure::Measure(McpModalMeasure::FSpan{Struck, Struck.Num(), 0.02}, Rate, Targets(MakeArrayView(&Mode, 1)));
    TestTrue(FString::Printf(TEXT("fitted from %.1f ms, past the 20 ms contact"), 1000.0 * Read.FitFromS), Read.FitFromS >= 0.02);
    TestTrue(FString::Printf(TEXT("the mode read at %.4f Hz"), Read.Modes[0].Hz), Read.Modes[0].bFound && FMath::Abs(Read.Modes[0].Hz / 1000.0 - 1.0) < 1e-5);
    TestTrue(FString::Printf(TEXT("nothing left over: %.2e"), Read.ResidualShare), Read.ResidualShare < 1e-6);
    return true;
}

// A render too short to read past the contact, or silent past it, is not read: the reading says why, and the judge
// fails the rules read from it with that reason rather than passing a fit of nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpModalUnreadTest, "EngineWire.Audio.Modal.Unread",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpModalUnreadTest::RunTest(const FString& Parameters)
{
    using namespace McpModalReadTestCases;
    const double Rate = 48000.0;
    const FVector3d Mode(1000.0, 5.0, 1.0);
    const TArray<float> Short = Ring(1500, Rate, MakeArrayView(&Mode, 1));
    const McpModalMeasure::FReading TooShort = McpModalMeasure::Measure(McpModalMeasure::FSpan{Short, Short.Num(), 0.0}, Rate, Targets(MakeArrayView(&Mode, 1)));
    TestTrue(TEXT("too short: ") + TooShort.Unread, TooShort.Unread.Contains(TEXT("too few")));
    TArray<float> Silent;
    Silent.SetNumZeroed(48000);
    Silent[0] = 0.5f;
    const McpModalMeasure::FReading Quiet = McpModalMeasure::Measure(McpModalMeasure::FSpan{Silent, Silent.Num(), 0.0005}, Rate, Targets(MakeArrayView(&Mode, 1)));
    TestTrue(TEXT("silent: ") + Quiet.Unread, Quiet.Unread.Contains(TEXT("silent")));
#if MCP_HAS_MODAL_GRAPH
    McpModalSteps::FDerived Derived;
    Derived.Bank.Targets = Targets(MakeArrayView(&Mode, 1));
    Derived.Bank.Targets[0].T60 = 6.907755278982137 / Mode.Y;
    Derived.Bank.Seconds = 1.0;
    const McpModalSteps::FJudged Judged = McpModalSteps::Judge(Derived, Silent);
    for (const TSharedPtr<FJsonValue>& Rule : Judged.Rules)
    {
        const TSharedPtr<FJsonObject> Each = Rule->AsObject();
        if (Each->GetStringField(TEXT("rule")) == TEXT("fit"))
        {
            TestFalse(TEXT("the fit of a silent render does not pass"), Each->GetBoolField(TEXT("pass")));
            TestTrue(TEXT("and says it was not measured: ") + Each->GetStringField(TEXT("detail")), Each->GetStringField(TEXT("detail")).StartsWith(TEXT("not measured")));
        }
    }
#endif
    return true;
}

// A mode the engine's band pass cannot ring at its decay, or that a contact pulse cannot drive, is refused rather than
// played at another decay or a gain of zero.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpModalUnplayableTest, "EngineWire.Audio.Modal.Unplayable",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpModalUnplayableTest::RunTest(const FString& Parameters)
{
    McpModalSynth::FBank Bank;
    Bank.SampleRate = 48000.0;
    Bank.ContactS = 0.0005;
    McpModalSynth::FTarget Target;
    Target.Hz = 1000.0;
    Target.T60 = 1e-4;
    Target.DecayPerS = 6.907755278982137 / Target.T60;
    Target.Amplitude = 1.0;
    Bank.Targets.Add(Target);
    FString Error;
    TestFalse(TEXT("a 0.1 ms ring is refused"), McpModalSynth::Calibrate(Bank, &Error));
    TestTrue(TEXT("naming the mode: ") + Error, Error.Contains(TEXT("1000.0 Hz")));
    return true;
}

// Inputs: counts that are fractional or past their range (an int32's included) and reals past theirs are refused,
// never clamped; a mesh asset's strike point is scaled with it, and its default strike is the top of the bounds as
// scaled, mirrored or not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpModalInputsTest, "EngineWire.Audio.Modal.Inputs",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpModalInputsTest::RunTest(const FString& Parameters)
{
    using namespace McpModalReadTestCases;
    struct FCase { const TCHAR* Field; double Value; };
    for (const FCase& Case : {FCase{TEXT("modes"), 2.5}, FCase{TEXT("modes"), 1e10}, FCase{TEXT("modes"), 0.0}, FCase{TEXT("voxels"), 199.0},
                              FCase{TEXT("voxels"), 3e9}, FCase{TEXT("maxSeconds"), 25.0}, FCase{TEXT("contactMs"), 0.01}})
    {
        McpModalSteps::FInputs In;
        FString Error, Code;
        TestFalse(FString::Printf(TEXT("%s %g is refused"), Case.Field, Case.Value), Read([&](FJsonObject& P) { P.SetNumberField(Case.Field, Case.Value); }, In, Error, Code));
        TestTrue(TEXT("naming it: ") + Error, Error.Contains(Case.Field) && Code == TEXT("INVALID_ARGUMENT"));
    }
    McpModalSteps::FInputs In;
    FString Error, Code;
    TestFalse(TEXT("a word for modes is refused"), Read([](FJsonObject& P) { P.SetStringField(TEXT("modes"), TEXT("many")); }, In, Error, Code));
    TestFalse(TEXT("a Poisson ratio of 0.5 is refused"), Read([](FJsonObject& P)
    {
        TSharedPtr<FJsonObject> Custom = MakeShared<FJsonObject>();
        Custom->SetNumberField(TEXT("youngPa"), 1e9);
        Custom->SetNumberField(TEXT("densityKgM3"), 1000.0);
        Custom->SetNumberField(TEXT("lossFactor"), 0.01);
        Custom->SetNumberField(TEXT("poisson"), 0.5);
        P.SetObjectField(TEXT("customMaterial"), Custom);
    }, In, Error, Code));
    TestFalse(TEXT("a scale with no volume is refused"), Read([](FJsonObject& P) { P.SetObjectField(TEXT("scale"), Vector(1, 0, 1)); }, In, Error, Code));
    TestTrue(TEXT("the largest counts are taken: ") + Error, Read([](FJsonObject& P) { P.SetNumberField(TEXT("modes"), 64); P.SetNumberField(TEXT("voxels"), 20000); }, In, Error, Code));
    TestTrue(TEXT("as asked"), In.Modes == 64 && In.Voxels == 20000);
    TestEqual(TEXT("a mesh's sound by default"), In.AssetPath, FString(TEXT("/Game/Audio/Impacts/MS_Cube_steel")));
    McpModalSteps::FInputs Scaled;
    TestTrue(TEXT("a scaled strike reads: ") + Error, Read([](FJsonObject& P)
    {
        P.SetObjectField(TEXT("scale"), Vector(2, 1, 1));
        P.SetObjectField(TEXT("strikeAt"), Vector(10, 0, 0));
    }, Scaled, Error, Code));
    TestTrue(FString::Printf(TEXT("struck at %s, the mesh's point scaled"), *Scaled.Strike.PointCm.ToString()), Scaled.Strike.PointCm.Equals(FVector(20, 0, 0), 1e-6));
    McpModalSteps::FInputs Mirrored;
    TestTrue(TEXT("a mirrored mesh reads: ") + Error, Read([](FJsonObject& P) { P.SetObjectField(TEXT("scale"), Vector(1, 1, -2)); }, Mirrored, Error, Code));
    TestTrue(FString::Printf(TEXT("struck by default at %s, the top of the scaled bounds"), *Mirrored.Strike.PointCm.ToString()), Mirrored.Strike.PointCm.Equals(FVector(0, 0, 100), 1e-6));
    return true;
}
// A mesh asset's sound is owned for that mesh (another mesh whose default lands on the same path is not its owner), its
// struck point is reported in strikeAt's space (the mesh's own, unscaled), and a caller held to other paths is refused
// the mesh by the path it gave, never by where the mesh is.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpModalSourceTest, "EngineWire.Audio.Modal.Source",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpModalSourceTest::RunTest(const FString& Parameters)
{
    using namespace McpModalReadTestCases;
    McpModalSteps::FInputs In;
    FString Error, Code;
    if (!TestTrue(TEXT("a scaled strike reads: ") + Error, Read([](FJsonObject& P)
    {
        P.SetObjectField(TEXT("scale"), Vector(2, 1, 1));
        P.SetObjectField(TEXT("strikeAt"), Vector(10, 0, 0));
    }, In, Error, Code)))
    {
        return false;
    }
    TestEqual(TEXT("owned for the mesh"), In.Owner, FString(TEXT("compile_impact_sound@/Engine/BasicShapes/Cube")));
    McpModalSteps::FDerived Derived;
    Derived.Bank.StrikeAtCm = In.Strike.PointCm;
    const TSharedPtr<FJsonObject> Reply = McpModalSteps::Report(In, Derived, nullptr);
    const TSharedPtr<FJsonObject> Struck = Reply->GetObjectField(TEXT("body"))->GetObjectField(TEXT("struckAt"));
    const FVector At(Struck->GetNumberField(TEXT("x")), Struck->GetNumberField(TEXT("y")), Struck->GetNumberField(TEXT("z")));
    TestTrue(FString::Printf(TEXT("struckAt %s is strikeAt, in the mesh's own space"), *At.ToString()), At.Equals(FVector(10, 0, 0), 1e-6));
    FMcpPathGateFixture Fixture;
    const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.A);
    McpModalSteps::FInputs Outside;
    TestFalse(TEXT("a mesh outside the caller's paths is refused"), Read([](FJsonObject&) {}, Outside, Error, Code));
    TestEqual(TEXT("as PATH_NOT_PERMITTED"), Code, FString(TEXT("PATH_NOT_PERMITTED")));
    TestTrue(TEXT("naming the path given: ") + Error, Error.StartsWith(TEXT("The static mesh at /Engine/BasicShapes/Cube.Cube leads outside")));
    return true;
}
#endif

#endif
