// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/McpMetaSoundRenderAssets.h"
#include "Domains/Audio/Modal/McpModalGraph.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_MODAL_GRAPH
namespace McpMetaSoundStopTestCases
{
// What each render's Done was given: [0] the strike rendered as the one-shot it is, [1] the same strike asked for as if
// its source played on.
struct FStops
{
    int32 Calls = 0;
    int32 Frames[2] = {-1, -1};
    FString Errors[2];
};

// One mode at 1 kHz ringing 0.1 s, its On Finished 0.1 s after On Play, written into a probe of its own.
UMetaSoundSource* Strike(FAutomationTestBase& Test)
{
    McpModalSynth::FBank Bank;
    Bank.SampleRate = 48000.0;
    Bank.ContactS = 0.0005;
    Bank.Seconds = 0.1;
    McpModalSynth::FTarget Target;
    Target.Hz = 1000.0;
    Target.T60 = 0.1;
    Target.DecayPerS = 6.907755278982137 / Target.T60;
    Target.Amplitude = 1.0;
    Bank.Targets.Add(Target);
    FString Error;
    const bool bCalibrated = McpModalSynth::Calibrate(Bank, &Error);
    UMetaSoundSource* Probe = McpMetaSoundRender::MakeProbe(TEXT("StopTestProbe"), nullptr);
    if (!Test.TestTrue(TEXT("the strike calibrates: ") + Error, bCalibrated) || !Test.TestTrue(TEXT("and is written: ") + Error, McpModalGraph::Write(*Probe, Bank, Error)))
    {
        Probe->MarkAsGarbage();
        return nullptr;
    }
    return Probe;
}
} // namespace McpMetaSoundStopTestCases

// A render asks for its frames: one that stops before them is cut short and fails, naming the frames it made, unless
// its job is a one-shot's whose source finished (On Finished), which has then played all it holds. A strike that rings
// 0.1 s, asked for 0.3 s, ends as a one-shot with its ring and no failure; asked for as if it played on, it fails.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMetaSoundRenderStopTest, "EngineWire.Audio.MetaSoundRender.Stopped", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMetaSoundRenderStopTest::RunTest(const FString& Parameters)
{
    using McpMetaSoundStopTestCases::FStops;
    const TSharedRef<FStops> Seen = MakeShared<FStops>();
    for (int32 I = 0; I < 2; ++I)
    {
        UMetaSoundSource* Probe = McpMetaSoundStopTestCases::Strike(*this);
        if (!Probe)
        {
            return false;
        }
        Probe->UnregisterGraphWithFrontend(); // as a sound is that nobody has played since the editor started
        McpMetaSoundRender::FJob Job = McpModalGraph::Job(*Probe, 48000.0, 0.3);
        Job.bDiscard = true;
        Job.bOneShot = I == 0;
        TArray<McpMetaSoundRender::FJob> Jobs;
        Jobs.Add(MoveTemp(Job));
        const McpMetaSoundRender::FDone Done = [Seen, I](const McpMetaSoundRender::FOutputRef& Output, const FString& Failed)
        {
            ++Seen->Calls;
            Seen->Frames[I] = Output->Rendered.Num() == 1 ? Output->Rendered[0].Left.Num() : -1;
            Seen->Errors[I] = Failed;
        };
        FString Error, Code;
        if (!TestTrue(TEXT("the strike's render starts: ") + Error, McpMetaSoundRender::Start(MoveTemp(Jobs), Done, McpMetaSoundRender::CallerNow(), Error, Code)))
        {
            return false;
        }
    }
    const double Until = FPlatformTime::Seconds() + 40.0;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Seen, Until]() {
        if (Seen->Calls < 2 && FPlatformTime::Seconds() < Until)
        {
            return false; // the core ticker renders them, tick by tick
        }
        TestEqual(TEXT("both renders end"), Seen->Calls, 2);
        TestEqual(TEXT("the one-shot ends where its source finishes, with no failure"), Seen->Errors[0], FString());
        TestTrue(FString::Printf(TEXT("having played its 0.1 s ring, short of the 14400 frames asked (%d)"), Seen->Frames[0]), Seen->Frames[0] >= 4000 && Seen->Frames[0] < 14400);
        TestTrue(TEXT("a render that is not a one-shot's fails when its source stops first: ") + Seen->Errors[1],
                 Seen->Errors[1].Contains(FString::Printf(TEXT("stopped after %d of the 14400 frames asked"), Seen->Frames[1])));
        TestTrue(TEXT("having made the frames it names"), Seen->Frames[1] >= 0 && Seen->Frames[1] < 14400);
        return true;
    }));
    return true;
}
#endif
