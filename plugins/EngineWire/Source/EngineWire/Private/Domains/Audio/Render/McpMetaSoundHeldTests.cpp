// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/McpMetaSoundRenderAssets.h"
#include "Domains/Audio/Modal/McpModalGraph.h"
#include "Domains/Audio/Music/McpMusicGraph.h"
#include "Domains/Audio/Music/McpMusicScore.h"
#include "Misc/AutomationTest.h"
#include "Sound/SoundWave.h"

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
