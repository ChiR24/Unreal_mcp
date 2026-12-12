// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/McpMetaSoundRenderAssets.h"
#include "Domains/Audio/Render/McpMetaSoundBudget.h"
#include "Domains/Audio/Modal/McpAudioGuards.h"
#include "Domains/Audio/Modal/McpModalGraph.h"
#include "Domains/Audio/Music/McpMusicGraph.h"
#include "Domains/Audio/Music/McpMusicScore.h"
#include "Async/Async.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundWave.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_GRAPH_IR_METASOUND
// The output running renders hold is bounded: a batch runs beside others only while its output and theirs fit the
// budget, and alone whatever its size; a job holds a float a frame for each of its channels.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMetaSoundRenderBudgetTest, "EngineWire.Audio.MetaSoundRender.Budget", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMetaSoundRenderBudgetTest::RunTest(const FString& Parameters)
{
    McpMetaSoundRender::FJob Job;
    Job.Frames = 48000;
    Job.Channels = 2;
    TestEqual(TEXT("a stereo second holds two floats a frame"), McpMetaSoundRender::HeldBytes(Job), int64(48000 * 2 * sizeof(float)));
    Job.Channels = 1;
    TestEqual(TEXT("a mono one, one"), McpMetaSoundRender::HeldBytes(Job), int64(48000 * sizeof(float)));
    const int64 Budget = McpMetaSoundRender::HeldBudget;
    TestTrue(TEXT("a batch larger than the budget runs alone"), McpMetaSoundRender::FitsBudget(0, 2 * Budget));
    TestFalse(TEXT("but not beside another"), McpMetaSoundRender::FitsBudget(1, 2 * Budget));
    TestTrue(TEXT("two halves run side by side"), McpMetaSoundRender::FitsBudget(Budget / 2, Budget / 2));
    TestFalse(TEXT("a byte more waits"), McpMetaSoundRender::FitsBudget(Budget / 2, Budget / 2 + 1));
    return true;
}

// The audio stream cache is shared: a batch runs beside the running ones only while its waves' streamed audio and theirs
// fit the cache together, in bytes and in chunks, and alone whatever its size; one the cache cannot hold alone is
// refused, naming both sizes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMetaSoundRenderStreamCacheTest, "EngineWire.Audio.MetaSoundRender.StreamCache", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMetaSoundRenderStreamCacheTest::RunTest(const FString& Parameters)
{
    using McpMetaSoundRender::FStreamed;
    const uint64 MiB = 1024 * 1024;
    const FStreamed Cache{64 * MiB, 100}, Running{40 * MiB, 40};
    TestTrue(TEXT("a batch that fits beside the running ones runs"), McpMetaSoundRender::FitsStreamCache(Running, FStreamed{20 * MiB, 20}, Cache));
    TestFalse(TEXT("one that does not waits"), McpMetaSoundRender::FitsStreamCache(Running, FStreamed{30 * MiB, 30}, Cache));
    TestFalse(TEXT("so does one past the cache's chunks"), McpMetaSoundRender::FitsStreamCache(FStreamed{MiB, 90}, FStreamed{MiB, 20}, Cache));
    TestTrue(TEXT("with nothing running, any batch runs"), McpMetaSoundRender::FitsStreamCache(FStreamed(), FStreamed{100 * MiB, 200}, Cache));
    TestTrue(TEXT("one the cache holds is not refused"), McpMetaSoundRender::StreamCacheError(FStreamed{64 * MiB, 100}, Cache).IsEmpty());
    const FString Error = McpMetaSoundRender::StreamCacheError(FStreamed{100 * MiB, 50}, Cache);
    TestTrue(TEXT("one it cannot hold alone is refused with both sizes: ") + Error, Error.Contains(TEXT("100.0 MiB")) && Error.Contains(TEXT("64.0 MiB")));
    return true;
}

// A batch's output keeps its share of the budget for as long as anything holds it: every reference, on any thread, and
// only the last one to go gives it back, so a batch waiting for its turn waits for the samples to be freed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMetaSoundRenderOutputHeldTest, "EngineWire.Audio.MetaSoundRender.OutputHoldsItsShare", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMetaSoundRenderOutputHeldTest::RunTest(const FString& Parameters)
{
    const int64 Before = McpMetaSoundRender::HeldNow(), Share = McpMetaSoundRender::HeldBudget / 2 + 1;
    TSharedPtr<McpMetaSoundRender::FOutput, ESPMode::ThreadSafe> Output = McpMetaSoundRender::MakeOutput(Share);
    TestEqual(TEXT("an output takes its share"), McpMetaSoundRender::HeldNow(), Before + Share);
    TestFalse(TEXT("a batch of the same size waits beside it"), McpMetaSoundRender::FitsBudget(McpMetaSoundRender::HeldNow(), Share));
    TSharedPtr<McpMetaSoundRender::FOutput, ESPMode::ThreadSafe> Deferred = Output; // a reply run on a later tick
    Output.Reset();
    TestEqual(TEXT("still taken while a deferred reply holds it"), McpMetaSoundRender::HeldNow(), Before + Share);
    // The last holder lets it go on a worker, as a proof read off the game thread does.
    Async(EAsyncExecution::ThreadPool, [Held = MoveTemp(Deferred)]() mutable { Held.Reset(); }).Wait();
    TestEqual(TEXT("given back when the last holder lets it go"), McpMetaSoundRender::HeldNow(), Before);
    return true;
}

// A render plays only what its caller may reach: the caller's own paths and the engine's content (a probe is transient,
// under /Engine/Transient). A wave from another team's folder, played or passed in, is refused before anything runs,
// and the refusal does not name it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMetaSoundRenderReachableTest, "EngineWire.Audio.MetaSoundRender.Reachable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMetaSoundRenderReachableTest::RunTest(const FString& Parameters)
{
    FMcpPathGateFixture Fixture;
    USoundWave* Noise = LoadObject<USoundWave>(nullptr, TEXT("/Engine/EngineSounds/WhiteNoise.WhiteNoise"));
    USoundWave* Theirs = Fixture.Make<USoundWave>(Fixture.TeamB, TEXT("SW_RenderTheirs"));
    McpMetaSoundRender::FJob Job;
    Job.Sound.Reset(McpMetaSoundRender::MakeProbe(TEXT("ReachableProbe"), nullptr));
    Job.Frames = 480;
    Job.Waves = {Fixture.Make<USoundWave>(Fixture.TeamA, TEXT("SW_RenderOurs")), Noise};
    McpMetaSoundRender::FJob Passed = Job;
    Passed.Parameters.Add(FAudioParameter(TEXT("Other"), Theirs));
    TestNotNull(TEXT("the engine's white noise"), Noise);
    TestTrue(TEXT("with no caller active, any path is reached"), McpMetaSoundRender::Reachable(Passed));
    {
        const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.A);
        TestTrue(TEXT("its own wave, the engine's and a transient probe are reached"), McpMetaSoundRender::Reachable(Job));
        TestFalse(TEXT("not a wave its parameters pass in from another team's folder"), McpMetaSoundRender::Reachable(Passed));
        TArray<McpMetaSoundRender::FJob> Jobs;
        Jobs.Add(Job);
        Jobs.Last().Waves.Add(Theirs);
        TestFalse(TEXT("nor one it plays from there"), McpMetaSoundRender::Reachable(Jobs.Last()));
        bool bDone = false;
        FString Error, Code;
        TestFalse(TEXT("a render of it does not start"), McpMetaSoundRender::Start(MoveTemp(Jobs), [&bDone](const McpMetaSoundRender::FOutputRef&, const FString&) { bDone = true; },
                                                                                   McpMetaSoundRender::CallerNow(), Error, Code));
        TestTrue(TEXT("and says why without naming it: ") + Error, Error.Contains(TEXT("outside the paths")) && !Error.Contains(TEXT("SW_RenderTheirs")));
        TestEqual(TEXT("as PATH_NOT_PERMITTED"), Code, FString(TEXT("PATH_NOT_PERMITTED")));
        TestFalse(TEXT("nor ever calls back"), bDone);
    }
    Job.Sound->MarkAsGarbage();
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_GRAPH_IR_METASOUND
// A batch is judged against the caller whose request asked for it, captured while that request ran (CallerNow), not
// against whichever request is active when it starts, or none (a compile's later pass starts from the core ticker): a
// render of another team's wave started for team A is refused with no caller active, and with team B's active.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMetaSoundRenderCallerTest, "EngineWire.Audio.MetaSoundRender.Caller", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMetaSoundRenderCallerTest::RunTest(const FString& Parameters)
{
    FMcpPathGateFixture Fixture;
    USoundWave* Theirs = Fixture.Make<USoundWave>(Fixture.TeamB, TEXT("SW_RenderCaller"));
    McpMetaSoundRender::FCaller CallerA;
    {
        const McpCapabilityPrincipal::FActiveRequestScope Active(&Fixture.A);
        CallerA = McpMetaSoundRender::CallerNow();
    }
    TestTrue(TEXT("the caller is captured while its request runs"), CallerA.IsValid() && CallerA->Identity == Fixture.A.Identity);
    const auto Jobs = [Theirs]()
    {
        TArray<McpMetaSoundRender::FJob> Out;
        McpMetaSoundRender::FJob& Job = Out.AddDefaulted_GetRef();
        Job.Sound.Reset(McpMetaSoundRender::MakeProbe(TEXT("CallerProbe"), nullptr));
        Job.bDiscard = true; // let go as the refused batch ends
        Job.Frames = 480;
        Job.Waves.Add(Theirs);
        return Out;
    };
    const McpMetaSoundRender::FDone Never = [this](const McpMetaSoundRender::FOutputRef&, const FString&) { AddError(TEXT("A refused batch called back.")); };
    FString Error, Code;
    TestFalse(TEXT("with no caller active, the captured one judges it"), McpMetaSoundRender::Start(Jobs(), Never, CallerA, Error, Code));
    TestEqual(TEXT("as PATH_NOT_PERMITTED"), Code, FString(TEXT("PATH_NOT_PERMITTED")));
    {
        const McpCapabilityPrincipal::FActiveRequestScope Active(&Fixture.B); // team B may reach the wave
        Code.Reset();
        TestFalse(TEXT("and with another request's caller active"), McpMetaSoundRender::Start(Jobs(), Never, CallerA, Error, Code));
        TestEqual(TEXT("as PATH_NOT_PERMITTED too"), Code, FString(TEXT("PATH_NOT_PERMITTED")));
    }
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_GRAPH_IR_METASOUND
// A batch that waits for its turn is judged again when the turn comes; one that then plays what its caller may not (its
// wave moved into another team's folder meanwhile) fails with PATH_NOT_PERMITTED in its output, as Start refuses one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMetaSoundRenderTurnRefusedTest, "EngineWire.Audio.MetaSoundRender.TurnRefused", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMetaSoundRenderTurnRefusedTest::RunTest(const FString& Parameters)
{
    const TSharedRef<FMcpPathGateFixture> Fixture = MakeShared<FMcpPathGateFixture>();
    USoundWave* Wave = Fixture->Make<USoundWave>(Fixture->TeamA, TEXT("SW_RenderTurn"));
    McpMetaSoundRender::FCaller CallerA;
    {
        const McpCapabilityPrincipal::FActiveRequestScope Active(&Fixture->A);
        CallerA = McpMetaSoundRender::CallerNow();
    }
    TArray<McpMetaSoundRender::FJob> Jobs;
    McpMetaSoundRender::FJob& Job = Jobs.AddDefaulted_GetRef();
    Job.Sound.Reset(McpMetaSoundRender::MakeProbe(TEXT("TurnProbe"), nullptr));
    Job.bDiscard = true;
    Job.Frames = 480;
    Job.Waves.Add(Wave);
    // The whole budget held, so the batch waits for its turn.
    TSharedPtr<McpMetaSoundRender::FOutput, ESPMode::ThreadSafe> Hold = McpMetaSoundRender::MakeOutput(McpMetaSoundRender::HeldBudget);
    const TSharedRef<FString> Code = MakeShared<FString>(), Failed = MakeShared<FString>();
    FString Error, StartCode;
    const bool bStarted = McpMetaSoundRender::Start(MoveTemp(Jobs), [Code, Failed](const McpMetaSoundRender::FOutputRef& Output, const FString& Why) { *Code = Output->Code; *Failed = Why.IsEmpty() ? FString(TEXT("(none)")) : Why; },
                                                    CallerA, Error, StartCode);
    TestTrue(FString::Printf(TEXT("a batch of its own wave starts waiting (%s)"), *Error), bStarted);
    UPackage* Theirs = Fixture->Make<USoundWave>(Fixture->TeamB, TEXT("SW_RenderTurnTheirs"))->GetOutermost();
    Wave->Rename(TEXT("SW_RenderTurnMoved"), Theirs, REN_DontCreateRedirectors | REN_NonTransactional);
    Hold.Reset();
    const double Until = FPlatformTime::Seconds() + 10.0;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture, Code, Failed, Until]() {
        if (Failed->IsEmpty() && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestTrue(TEXT("its turn finds the wave outside the caller's paths: ") + *Failed, Failed->Contains(TEXT("outside the paths")) && !Failed->Contains(TEXT("SW_RenderTurn")));
        TestEqual(TEXT("as PATH_NOT_PERMITTED"), *Code, FString(TEXT("PATH_NOT_PERMITTED")));
        return true;
    }));
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_MUSIC_GRAPH
// A render reaches what its graph references, not only the waves it names: each MetaSound it plays as a node (the
// editor's referenced asset classes, which also hold a preset's parent) and all that one references in turn, and any
// other asset the source names. Team A is refused a render of a graph that plays team B's MetaSound as a node, one whose
// node graph plays team B's wave, or one that names team B's sound class; the wave a node graph plays is held in
// memory with the render's own.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMetaSoundRenderGraphReachesTest, "EngineWire.Audio.MetaSoundRender.GraphReaches", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMetaSoundRenderGraphReachesTest::RunTest(const FString& Parameters)
{
    FMcpPathGateFixture Fixture;
    FSetProperty* Nodes = FindFProperty<FSetProperty>(UMetaSoundSource::StaticClass(), TEXT("ReferencedAssetClassObjects"));
    if (!TestNotNull(TEXT("a MetaSound keeps the graphs it plays as nodes"), Nodes))
    {
        return false;
    }
    const auto PlaysAsNode = [Nodes](UMetaSoundSource& Graph, UObject* Node)
    {
        FScriptSetHelper Set(Nodes, Nodes->ContainerPtrToValuePtr<void>(&Graph));
        TObjectPtr<UObject> Element(Node);
        Set.AddElement(&Element);
    };
    const auto Probe = [](McpMetaSoundRender::FJob& Job) { Job.Sound.Reset(McpMetaSoundRender::MakeProbe(TEXT("GraphReachesProbe"), nullptr)); };
    McpMetaSoundRender::FJob Theirs, ViaNode, Classed;
    Probe(Theirs);
    Probe(ViaNode);
    Probe(Classed);
    McpMusicScore::FStem Stem;
    Stem.Wave = Fixture.Make<USoundWave>(Fixture.TeamB, TEXT("SW_RenderNode"));
    Stem.Path = Stem.Wave->GetPathName();
    Stem.Frames = Stem.LoopFrames = 4800;
    Stem.Channels = 1;
    Stem.SampleRate = 48000.0;
    McpMetaSoundRender::FJob Node;
    FString Error;
    if (!TestTrue(TEXT("a node graph that plays a wave is written: ") + Error, McpMusicGraph::StemProbe(Stem, 480, Node, Error)))
    {
        return false;
    }
    PlaysAsNode(*Theirs.Sound, Fixture.Make<UMetaSoundSource>(Fixture.TeamB, TEXT("MS_RenderTheirs")));
    PlaysAsNode(*ViaNode.Sound, Node.Sound.Get());
    Classed.Sound->SoundClassObject = Fixture.Make<USoundClass>(Fixture.TeamB, TEXT("SC_RenderTheirs"));
    TestTrue(TEXT("the wave a node graph plays is held with the render's own"), McpMetaSoundRender::PlayedWaves(ViaNode).Contains(Stem.Wave));
    {
        const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.A);
        TestFalse(TEXT("team A does not reach team B's MetaSound played as a node"), McpMetaSoundRender::Reachable(Theirs));
        TestFalse(TEXT("nor team B's wave a node graph plays"), McpMetaSoundRender::Reachable(ViaNode));
        TestFalse(TEXT("nor team B's sound class the source names"), McpMetaSoundRender::Reachable(Classed));
        TestFalse(TEXT("and the handlers' guard refuses it"), McpAudioGuards::PermitsPlaying(ViaNode, Error));
        TestFalse(TEXT("without naming it: ") + Error, Error.Contains(TEXT("SW_RenderNode")));
    }
    {
        const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.B);
        TestTrue(TEXT("team B reaches all three"), McpMetaSoundRender::Reachable(Theirs) && McpMetaSoundRender::Reachable(ViaNode) && McpMetaSoundRender::Reachable(Classed));
    }
    for (McpMetaSoundRender::FJob* Each : {&Theirs, &ViaNode, &Classed, &Node})
    {
        Each->Sound->MarkAsGarbage();
    }
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_MUSIC_GRAPH && MCP_HAS_MODAL_GRAPH
// The waves a render has in memory before it starts are found where its job plays them: a Wave Player's wave in its
// graph's document (a graph made by hand names its waves nowhere else) and a wave its parameters pass in. A graph that
// plays no wave holds none.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMetaSoundRenderPlayedWavesTest, "EngineWire.Audio.MetaSoundRender.PlayedWaves", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMetaSoundRenderPlayedWavesTest::RunTest(const FString& Parameters)
{
    USoundWave* Noise = LoadObject<USoundWave>(nullptr, TEXT("/Engine/EngineSounds/WhiteNoise.WhiteNoise"));
    USoundWave* Ping = LoadObject<USoundWave>(nullptr, TEXT("/Engine/EngineSounds/1kSineTonePing.1kSineTonePing"));
    if (!TestNotNull(TEXT("the engine's white noise"), Noise) || !TestNotNull(TEXT("and its ping"), Ping))
    {
        return false;
    }
    McpMusicScore::FStem Stem;
    Stem.Path = Noise->GetPathName();
    Stem.Wave = Noise;
    Stem.Frames = Stem.LoopFrames = 48000;
    Stem.Channels = 1;
    Stem.SampleRate = 48000.0;
    McpMetaSoundRender::FJob Job;
    FString Error;
    if (!TestTrue(TEXT("a Wave Player probe is written: ") + Error, McpMusicGraph::StemProbe(Stem, 2400, Job, Error)))
    {
        return false;
    }
    Job.Waves.Reset(); // only its graph names the wave now
    TestTrue(TEXT("the wave its graph plays is held"), McpMetaSoundRender::PlayedWaves(Job).Contains(Noise));
    Job.Parameters.Add(FAudioParameter(TEXT("Other"), Ping));
    const TArray<USoundWave*> Played = McpMetaSoundRender::PlayedWaves(Job);
    TestTrue(TEXT("and one its parameters pass in"), Played.Contains(Ping));
    TestEqual(TEXT("each held once"), McpMetaSoundRender::WaveAudio(Played).Num(), 2);
    Job.Sound->MarkAsGarbage();
    UMetaSoundSource* Silent = McpMetaSoundRender::MakeProbe(TEXT("PlayedWavesProbe"), nullptr);
    TestEqual(TEXT("a graph that plays no wave holds none"), McpMetaSoundRender::WaveAudio(McpMetaSoundRender::PlayedWaves(McpModalGraph::Job(*Silent, 48000.0, 0.1))).Num(), 0);
    Silent->MarkAsGarbage();
    return true;
}
#endif
