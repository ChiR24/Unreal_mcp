// Copyright (c) 2025 EngineWire Contributors

#include "Audio.h"
#include "Domains/Audio/McpMetaSoundRenderAssets.h"
#include "Domains/Audio/Modal/McpModalGraph.h"
#include "Domains/Audio/Music/McpMusicGraph.h"
#include "Domains/Audio/Music/McpMusicScore.h"
#include "Factories/SoundFactory.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Sound/SoundWave.h"
#include "UObject/Package.h"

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
    TSharedPtr<McpMetaSoundRender::FOutput, ESPMode::ThreadSafe> Kept; // the output, held as a deferred reply holds it
    int64 TakenWhileKept = 0;
};
} // namespace McpMetaSoundRenderTestCases

// A strike rendered from the core ticker: Start returns before any of it is rendered (the game thread is not held
// while the graph builds), Done runs once, on a later tick, with the frames asked for and the strike in them, and the
// probe made for it is let go as the render ends. The batch's share of the budget stays taken while its output is held
// (as a reply deferred behind another request holds it) and is given back when the output goes. A job with no source
// starts nothing and never calls Done.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMetaSoundRenderTest, "EngineWire.Audio.MetaSoundRender.Bank", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMetaSoundRenderTest::RunTest(const FString& Parameters)
{
    using McpMetaSoundRenderTestCases::FSeen;
    const TSharedRef<FSeen> Seen = MakeShared<FSeen>();
    const McpMetaSoundRender::FDone Count = [Seen](const McpMetaSoundRender::FOutputRef& Output, const FString& Error)
    {
        ++Seen->Calls;
        Seen->Error = Error;
        Seen->Kept = Output;
        const TArray<McpMetaSoundRender::FRendered>& Rendered = Output->Rendered;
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
    FString Error, Code;
    TestFalse(TEXT("a job with no source starts nothing"), McpMetaSoundRender::Start(MoveTemp(None), Count, McpMetaSoundRender::CallerNow(), Error, Code));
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
    FString Unplayable;
    const bool bCalibrated = McpModalSynth::Calibrate(Bank, &Unplayable);
    if (!TestTrue(TEXT("the strike's mode is one the engine's band pass rings: ") + Unplayable, bCalibrated))
    {
        return false;
    }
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
    const int64 Share = McpMetaSoundRender::HeldBytes(Job), Before = McpMetaSoundRender::HeldNow();
    TArray<McpMetaSoundRender::FJob> Jobs;
    Jobs.Add(MoveTemp(Job));
    const TWeakObjectPtr<UMetaSoundSource> Weak(Probe);
    TestTrue(TEXT("the render starts"), McpMetaSoundRender::Start(MoveTemp(Jobs), Count, McpMetaSoundRender::CallerNow(), Error, Code));
    TestEqual(TEXT("and Start returns before it renders"), Seen->Calls, 0);
    const double Until = FPlatformTime::Seconds() + 40.0;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Seen, Weak, Frames, Until, Share, Before]() {
        if (Seen->Calls == 0 && FPlatformTime::Seconds() < Until)
        {
            return false; // the core ticker renders it, tick by tick
        }
        if (Seen->Settled == 0.0)
        {
            Seen->Settled = FPlatformTime::Seconds() + 0.25; // a few ticks more: Done must not run again
            Seen->TakenWhileKept = McpMetaSoundRender::HeldNow();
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
        TestEqual(TEXT("its share of the budget stays taken while its output is held"), Seen->TakenWhileKept, Before + Share);
        Seen->Kept.Reset();
        TestEqual(TEXT("and is given back when the output goes"), McpMetaSoundRender::HeldNow(), Before);
        return true;
    }));
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_MUSIC_GRAPH
namespace McpMetaSoundRenderTestCases
{
constexpr int32 ToneRate = 48000;
constexpr int32 ToneFrames = 9600; // 0.2 s
constexpr int32 ToneOnset = 240;   // half a block in

// A wave imported now and rendered twice through a Wave Player probe: first with its audio built but in no cache (the
// state a one-shot is in on the render right after its import), then again with it in memory.
struct FTone
{
    TStrongObjectPtr<USoundWave> Wave;
    TArray<McpMetaSoundRender::FWaveAudio> Audio;
    TArray<TArray<float>> Renders;
    FString Error;
    bool bRendering = false;
    double Until = 0.0;
};

// Silent but for a 1 kHz tone from ToneOnset, imported as a Sound Wave in the transient package by the editor's own
// importer: its platform data is then built on a task and its audio streamed after the zeroth chunk.
USoundWave* ImportTone()
{
    TArray<int16> Pcm;
    Pcm.SetNumZeroed(ToneFrames);
    for (int32 Frame = ToneOnset; Frame < ToneFrames; ++Frame)
    {
        Pcm[Frame] = int16(16384.0 * FMath::Sin(2.0 * UE_DOUBLE_PI * 1000.0 * (Frame - ToneOnset) / ToneRate));
    }
    TArray<uint8> File;
    SerializeWaveFile(File, reinterpret_cast<const uint8*>(Pcm.GetData()), Pcm.Num() * int32(sizeof(int16)), 1, ToneRate);
    USoundFactory* Factory = NewObject<USoundFactory>(); // its FactoryCreateBinary is public (UFactory's is protected)
    UPackage* Transient = GetTransientPackage();
    const FName Name = MakeUniqueObjectName(Transient, USoundWave::StaticClass(), FName(TEXT("RenderTestTone")));
    const uint8* Data = File.GetData();
    return Cast<USoundWave>(Factory->FactoryCreateBinary(USoundWave::StaticClass(), Transient, Name, RF_Transient, nullptr, TEXT("WAV"), Data, Data + File.Num(), GWarn));
}

// The first frame at half the tone's level: where the tone starts as played.
int32 Onset(const TArray<float>& Left)
{
    return Left.IndexOfByPredicate([](const float Sample) { return FMath::Abs(Sample) >= 0.25f; });
}

// The tone through a probe's Wave Player, its wave named for the render to have in memory before it starts.
bool RenderTone(const TSharedRef<FTone>& Tone)
{
    McpMusicScore::FStem Stem;
    Stem.Path = Tone->Wave->GetPathName();
    Stem.Wave = Tone->Wave.Get();
    Stem.Frames = Stem.LoopFrames = ToneFrames;
    Stem.Channels = 1;
    Stem.SampleRate = ToneRate;
    TArray<McpMetaSoundRender::FJob> Jobs;
    if (!McpMusicGraph::StemProbe(Stem, ToneRate / 20, Jobs.AddDefaulted_GetRef(), Tone->Error))
    {
        return false;
    }
    Tone->bRendering = true;
    FString Code;
    return McpMetaSoundRender::Start(MoveTemp(Jobs), [Tone](const McpMetaSoundRender::FOutputRef& Output, const FString& Error)
    {
        Tone->Error = Error;
        Tone->Renders.Add(Output->Rendered.Num() == 1 ? Output->Rendered[0].Left : TArray<float>()); // a copy: the output goes
        Tone->bRendering = false;
    }, McpMetaSoundRender::CallerNow(), Tone->Error, Code);
}
} // namespace McpMetaSoundRenderTestCases

// A Wave Player whose wave's audio is not in memory plays silence in its place and starts late, so a render waits for
// the audio of every Sound Wave its job names. The first round of asking does not find a wave just imported in memory;
// asking again on later ticks brings in every streamed chunk past the zeroth and holds it. With that audio let go and
// trimmed from the stream cache, a render of the wave starts it on the same frame, sample for sample, as a render made
// once it is in memory.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMetaSoundRenderWavesTest, "EngineWire.Audio.MetaSoundRender.WavesInMemory", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMetaSoundRenderWavesTest::RunTest(const FString& Parameters)
{
    using namespace McpMetaSoundRenderTestCases;
    const TSharedRef<FTone> Tone = MakeShared<FTone>();
    Tone->Wave.Reset(ImportTone());
    if (!TestTrue(TEXT("the tone is imported"), Tone->Wave.IsValid()))
    {
        return false;
    }
    Tone->Audio = McpMetaSoundRender::WaveAudio({Tone->Wave.Get()});
    TestTrue(TEXT("a wave just imported is not in memory on the first ask"), McpMetaSoundRender::AskWaves(Tone->Audio, Tone->Error) == McpMetaSoundRender::EWavesIn::Waiting);
    Tone->Until = FPlatformTime::Seconds() + 60.0;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Tone]() {
        const bool bLate = FPlatformTime::Seconds() > Tone->Until;
        bool bGoesOn = false;
        if (!Tone->Audio.IsEmpty())
        {
            const McpMetaSoundRender::EWavesIn In = McpMetaSoundRender::AskWaves(Tone->Audio, Tone->Error);
            if (In == McpMetaSoundRender::EWavesIn::Waiting && !bLate)
            {
                return false;
            }
            const TArray<FAudioChunkHandle>& Chunks = Tone->Audio[0].Chunks;
            int32 Held = 0;
            for (int32 Index = 1; Index < Chunks.Num(); ++Index)
            {
                Held += Chunks[Index].IsValid() ? 1 : 0;
            }
            TestTrue(TEXT("asking again brings its audio into memory"), In == McpMetaSoundRender::EWavesIn::In);
            TestTrue(TEXT("streamed past the zeroth chunk"), Chunks.Num() >= 2);
            TestEqual(TEXT("every later chunk held"), Held, Chunks.Num() - 1);
            Tone->Audio.Reset();
            IStreamingManager::Get().GetAudioStreamingManager().TrimMemory(MAX_uint64);
            bGoesOn = In == McpMetaSoundRender::EWavesIn::In && TestTrue(TEXT("the render right after its load starts"), RenderTone(Tone));
        }
        else if (Tone->bRendering && !bLate)
        {
            return false;
        }
        else if (Tone->Renders.Num() == 1 && Tone->Error.IsEmpty() && !bLate)
        {
            bGoesOn = TestTrue(TEXT("the render in memory starts"), RenderTone(Tone));
        }
        else
        {
            TestEqual(TEXT("both renders done"), Tone->Renders.Num(), 2);
            if (Tone->Renders.Num() == 2)
            {
                const TArray<float>& First = Tone->Renders[0];
                const TArray<float>& Again = Tone->Renders[1];
                TestTrue(TEXT("the tone is heard"), Onset(Again) != INDEX_NONE);
                TestEqual(TEXT("the render right after its load starts it on the same frame"), Onset(First), Onset(Again));
                float Worst = First.Num() == Again.Num() ? 0.f : 1.f;
                for (int32 Frame = 0; Frame < First.Num() && Frame < Again.Num(); ++Frame)
                {
                    Worst = FMath::Max(Worst, FMath::Abs(First[Frame] - Again[Frame]));
                }
                TestTrue(TEXT("sample for sample"), Worst < 1e-4f);
            }
        }
        if (!bGoesOn)
        {
            TestEqual(TEXT("no failure"), Tone->Error, FString());
            Tone->Wave->MarkAsGarbage();
        }
        return !bGoesOn;
    }));
    return true;
}
#endif
