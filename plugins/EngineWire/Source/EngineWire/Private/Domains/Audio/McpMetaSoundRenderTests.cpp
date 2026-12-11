// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Modal/McpModalGraph.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_MODAL_GRAPH
namespace McpMetaSoundRenderTestCases
{
// What Done was given, and how often.
struct FSeen
{
    int32 Calls = 0;
    int32 Frames = 0;
    float Peak = 0.f;
    FString Error;
    double Settled = 0.0; // when the test stops waiting for a second call
};
} // namespace McpMetaSoundRenderTestCases

// A strike rendered from the core ticker: Start returns before any of it is rendered (the game thread is not held
// while the graph builds), Done runs once, on a later tick, with the frames asked for and the strike in them, and the
// probe made for it is let go as the render ends. A job with no source starts nothing and never calls Done.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMetaSoundRenderTest, "EngineWire.Audio.MetaSoundRender", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMetaSoundRenderTest::RunTest(const FString& Parameters)
{
    using McpMetaSoundRenderTestCases::FSeen;
    const TSharedRef<FSeen> Seen = MakeShared<FSeen>();
    const McpMetaSoundRender::FDone Count = [Seen](TArray<McpMetaSoundRender::FRendered>&& Rendered, const FString& Error)
    {
        ++Seen->Calls;
        Seen->Error = Error;
        Seen->Frames = Rendered.Num() == 1 ? Rendered[0].Left.Num() : -1;
        for (const McpMetaSoundRender::FRendered& Each : Rendered)
        {
            for (const float Sample : Each.Left)
            {
                Seen->Peak = FMath::Max(Seen->Peak, FMath::Abs(Sample));
            }
        }
    };
    TArray<McpMetaSoundRender::FJob> None;
    None.AddDefaulted();
    FString Error;
    TestFalse(TEXT("a job with no source starts nothing"), McpMetaSoundRender::Start(MoveTemp(None), Count, Error));
    TestEqual(TEXT("and says so"), Error, FString(TEXT("No MetaSound to render.")));

    // One mode at 1 kHz ringing 0.2 s, rendered for 0.1 s from its first sound: the source is still sounding at the end.
    McpModalSynth::FBank Bank;
    Bank.SampleRate = 48000.0;
    Bank.ContactS = 0.0005;
    Bank.Seconds = 0.2;
    McpModalSynth::FTarget Target;
    Target.Hz = 1000.0;
    Target.T60 = 0.2;
    Target.DecayPerS = 6.907755278982137 / Target.T60;
    Target.Amplitude = 1.0;
    Bank.Targets.Add(Target);
    McpModalSynth::Calibrate(Bank);
    UMetaSoundSource* Probe = McpMetaSoundRender::MakeProbe(TEXT("RenderTestProbe"), nullptr);
    FString WriteError;
    if (!TestTrue(TEXT("the strike is written"), McpModalGraph::Write(*Probe, Bank, WriteError)))
    {
        AddError(WriteError);
        Probe->MarkAsGarbage();
        return false;
    }
    McpMetaSoundRender::FJob Job = McpModalGraph::Job(*Probe, Bank.SampleRate, 0.1);
    Job.bDiscard = true;
    const int32 Frames = Job.Frames;
    TArray<McpMetaSoundRender::FJob> Jobs;
    Jobs.Add(MoveTemp(Job));
    const TWeakObjectPtr<UMetaSoundSource> Weak(Probe);
    TestTrue(TEXT("the render starts"), McpMetaSoundRender::Start(MoveTemp(Jobs), Count, Error));
    TestEqual(TEXT("and Start returns before it renders"), Seen->Calls, 0);
    const double Until = FPlatformTime::Seconds() + 40.0;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Seen, Weak, Frames, Until]() {
        if (Seen->Calls == 0 && FPlatformTime::Seconds() < Until)
        {
            return false; // the core ticker renders it, tick by tick
        }
        if (Seen->Settled == 0.0)
        {
            Seen->Settled = FPlatformTime::Seconds() + 0.25; // a few ticks more: Done must not run again
        }
        if (FPlatformTime::Seconds() < Seen->Settled)
        {
            return false;
        }
        TestEqual(TEXT("Done runs once"), Seen->Calls, 1);
        TestEqual(TEXT("with no failure"), Seen->Error, FString());
        TestEqual(TEXT("and the frames asked for"), Seen->Frames, Frames);
        TestTrue(TEXT("which hold the strike"), Seen->Peak > 1e-3f);
        TestFalse(TEXT("the probe is let go as the render ends"), Weak.IsValid());
        return true;
    }));
    return true;
}
#endif
