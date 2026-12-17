// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/Check/McpMusicCheckParts.h"
#include "Domains/Audio/Music/McpBeatTrack.h"
#include "Domains/Audio/Music/McpMusicCheck.h"
#include "Domains/Audio/Music/McpMusicSteps.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include <limits>

#if WITH_DEV_AUTOMATION_TESTS
namespace McpMusicReadCases
{
TSharedPtr<FJsonObject> Ask(const TCHAR* Json)
{
    TSharedPtr<FJsonObject> Out;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Out);
    return Out;
}

// A score at 120 BPM in 4 on bar quanta (a 2 s bar, a 0.5 s crossfade), its stems four seconds of noise each (Signals
// names each stem's noise: two stems on one seed play one signal), and the graph the compiler writes for it.
struct FCase
{
    McpMusicScore::FScore Score;
    McpMusicCheck::FWritten Written;
};

FCase Make(const TArray<int32>& Signals, const TArray<TArray<double>>& Rows)
{
    FCase Out;
    Out.Score.SampleRate = 48000.0;
    Out.Score.BarFrames = 96000.0;
    Out.Written.bStereo = Out.Written.bHasState = Out.Written.bClockOnPlay = true;
    Out.Written.bOneShot = false;
    Out.Written.Clocks = 1;
    Out.Written.PeriodS = 2.0;
    for (int32 I = 0; I < Signals.Num(); ++I)
    {
        McpMusicScore::FStem Stem;
        Stem.Path = FString::Printf(TEXT("/Game/T/Noise%d.Noise%d"), I, I);
        Stem.Frames = Stem.LoopFrames = 192000;
        Stem.LoopBars = 2;
        Stem.PeakLinear = 0.5;
        FRandomStream Noise(Signals[I]);
        for (int32 N = 0; N < Stem.Frames; ++N)
        {
            Stem.Left.Add(Noise.FRandRange(-0.5f, 0.5f));
        }
        Stem.Right = Stem.Left;
        Out.Score.Stems.Add(MoveTemp(Stem));
        McpMusicCheck::FWrittenStem Written;
        Written.WavePath = Out.Score.Stems[I].Path;
        Written.bPlayOnPlay = Written.bLoop = Written.bMaintainSync = Written.bIndexFromState = Written.bLatchOnClock = Written.bLeft = Written.bRight = true;
        Written.StartTimeS = Written.LoopStartS = 0.5 / 48000.0;
        Written.LoopDurationS = 4.0;
        Written.FadeS = 0.5;
        for (const TArray<double>& Row : Rows)
        {
            Written.Gains.Add(Row[I]);
        }
        Out.Written.Stems.Add(Written);
    }
    for (int32 S = 0; S < Rows.Num(); ++S)
    {
        Out.Score.States.Add({FString::Printf(TEXT("S%d"), S), Rows[S]});
    }
    return Out;
}

// The render of Case's schedule exactly as the model plays it (no latency), audited.
McpMusicCheck::FAudit Played(const FCase& Case)
{
    int32 Frames = 0;
    const TArray<McpMusicCheck::FRequest> Requests = McpMusicCheck::Schedule(Case.Score, 480, Frames);
    TArray<float> Left, Right;
    Left.SetNumZeroed(Frames);
    Right.SetNumZeroed(Frames);
    const McpMusicCheck::FPlayback Model(Case.Written, Case.Score, 480, Requests, Left, Right);
    TArray<float> Out;
    Out.SetNumZeroed(Frames);
    for (int32 N = 0; N < Frames; ++N)
    {
        for (int32 I = 0; I < Model.K; ++I)
        {
            const int32 P = Model.Position(I, N);
            Out[N] += P == INDEX_NONE ? 0.f : float(Model.GainAt(I, N) * Case.Score.Stems[I].Left[P]);
        }
    }
    return McpMusicCheck::Audit(Case.Written, Case.Score, 480, Requests, Out, Out);
}

const McpMusicCheck::FRule* Rule(const McpMusicCheck::FChecked& Checked, const TCHAR* Name)
{
    return Checked.Rules.FindByPredicate([&](const McpMusicCheck::FRule& Each) { return Each.Name == Name; });
}
} // namespace McpMusicReadCases

// The timing a request names, read whole and in range or refused (never clamped): a fractional meter, a phrase of ten
// billion bars, a crossfade as long as the quantum, a negative one, a count sent as text. The crossfade defaults to a
// beat, or half of one on a beat quantum, so it fits before the next change.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMusicQuantumTest, "EngineWire.Audio.Music.Quantum", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMusicQuantumTest::RunTest(const FString& Parameters)
{
    using McpMusicReadCases::Ask;
    FString Error;
    McpMusicScore::FScore Score;
    TestTrue(TEXT("none named: 4 beats on bar quanta"), McpMusicSteps::ReadQuantum(Ask(TEXT("{}")), Score, Error) && Score.QuantumBeats == 4 && Score.FadeBeats == 1.0);
    Score = McpMusicScore::FScore();
    TestTrue(TEXT("a beat quantum fades over half a beat"), McpMusicSteps::ReadQuantum(Ask(TEXT("{\"quantum\": \"beat\"}")), Score, Error) && Score.FadeBeats == 0.5);
    Score = McpMusicScore::FScore();
    TestTrue(TEXT("phrases of 2 bars in 3"), McpMusicSteps::ReadQuantum(Ask(TEXT("{\"beatsPerBar\": 3, \"quantum\": \"phrase\", \"phraseBars\": 2}")), Score, Error) &&
                                                 Score.QuantumBeats == 6 && Score.PhraseBars == 2);
    const TCHAR* Refused[] = {TEXT("{\"beatsPerBar\": 3.5}"), TEXT("{\"beatsPerBar\": 17}"), TEXT("{\"beatsPerBar\": \"4\"}"),
                              TEXT("{\"quantum\": \"phrase\", \"phraseBars\": 1e10}"), TEXT("{\"crossfadeBeats\": 4}"), TEXT("{\"crossfadeBeats\": -1}"),
                              TEXT("{\"quantum\": \"beat\", \"crossfadeBeats\": 1}")};
    for (const TCHAR* Json : Refused)
    {
        Score = McpMusicScore::FScore();
        TestFalse(FString::Printf(TEXT("%s is refused"), Json), McpMusicSteps::ReadQuantum(Ask(Json), Score, Error));
    }
    return true;
}

// A proof is refused before it plays when its schedule's last change and fade end past the one render it plays (150 s,
// or less where the score's render and one per stem would hold more than 1 GiB of samples), worked out before any frame
// count becomes an int32, or (compiling) when the crossfade does not end a block before the next change can land.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMusicProvableTest, "EngineWire.Audio.Music.Provable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMusicProvableTest::RunTest(const FString& Parameters)
{
    FString Error;
    McpMusicReadCases::FCase Ten = McpMusicReadCases::Make({1}, {});
    for (int32 S = 0; S < 10; ++S)
    {
        Ten.Score.States.Add({FString::Printf(TEXT("S%d"), S), {0.1 * S}});
    }
    TestTrue(TEXT("ten states on 2 s quanta fit"), McpMusicCheck::Provable(Ten.Score, 480, true, Error));
    // The renders' bytes bound them too: the score and sixteen stems at 192 kHz hold 1 GiB of samples in about 41 s.
    McpMusicReadCases::FCase Dense = Ten;
    Dense.Score.SampleRate = 192000.0;
    Dense.Score.BarFrames = 384000.0; // still a 2 s bar
    const McpMusicScore::FStem First = Dense.Score.Stems[0]; // a copy: an element is never added to its own array
    while (Dense.Score.Stems.Num() < 16)
    {
        Dense.Score.Stems.Add(First);
    }
    TestFalse(TEXT("sixteen stems at 192 kHz cannot hold ten states' changes"), McpMusicCheck::Provable(Dense.Score, 480, false, Error));
    TestTrue(TEXT("and the refusal says the samples run past 1 GiB"), Error.Contains(TEXT("1 GiB")));
    int32 Frames = 0;
    McpMusicCheck::Schedule(Dense.Score, 480, Frames);
    TestTrue(TEXT("the render is held to the bytes"), int64(Frames) * 17 * 2 * int64(sizeof(float)) <= McpMusicCheck::MaxProofBytes);
    Dense.Score.SampleRate = 48000.0;
    Dense.Score.BarFrames = 96000.0;
    TestTrue(TEXT("but they fit at 48 kHz"), McpMusicCheck::Provable(Dense.Score, 480, false, Error));
    // Phrases of 64 bars of 16 slow beats, 64 states: the last change lies past an int32 of frames, and is refused, not
    // wrapped.
    McpMusicReadCases::FCase Vast = Ten;
    Vast.Score.BeatsPerBar = 16;
    Vast.Score.QuantumBeats = 16 * 64;
    Vast.Score.BarFrames = 32.0 * 48000.0;
    while (Vast.Score.States.Num() < 64)
    {
        Vast.Score.States.Add({FString::Printf(TEXT("S%d"), Vast.Score.States.Num()), {0.5}});
    }
    TestFalse(TEXT("a schedule past an int32 of frames is refused"), McpMusicCheck::Provable(Vast.Score, 480, false, Error));
    McpMusicReadCases::FCase Many = Ten;
    while (Many.Score.States.Num() < 64)
    {
        Many.Score.States.Add({FString::Printf(TEXT("S%d"), Many.Score.States.Num()), {0.5}});
    }
    TestFalse(TEXT("64 states on 2 s quanta do not"), McpMusicCheck::Provable(Many.Score, 480, true, Error));
    TestTrue(TEXT("and the refusal says what to change"), Error.Contains(TEXT("fewer states or a shorter quantum")));
    Ten.Score.FadeBeats = 3.99; // 1.995 s, past the 1.99 s a 480-frame block leaves
    TestFalse(TEXT("a crossfade into the last block is refused"), McpMusicCheck::Provable(Ten.Score, 480, true, Error));
    TestTrue(TEXT("but an audit of a kept graph still plays"), McpMusicCheck::Provable(Ten.Score, 480, false, Error));
    return true;
}

// A graph keeps time only with one clock, started by On Play, on a finite positive period set on it (not fed), and every
// gain table State indexes latched on it. Two graphs share a proof only when they read back alike.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMusicClockDrivesTest, "EngineWire.Audio.Music.ClockDrives", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMusicClockDrivesTest::RunTest(const FString& Parameters)
{
    FString Error;
    const McpMusicReadCases::FCase Good = McpMusicReadCases::Make({1, 2}, {{1.0, 0.0}, {1.0, 1.0}});
    TestTrue(TEXT("the compiler's graph keeps time"), McpMusicCheck::ClockDrives(Good.Written, Error));
    McpMusicCheck::FWritten Bad = Good.Written;
    Bad.Clocks = 0;
    TestFalse(TEXT("no clock"), McpMusicCheck::ClockDrives(Bad, Error));
    Bad = Good.Written;
    Bad.bClockOnPlay = false;
    TestFalse(TEXT("a clock nothing starts"), McpMusicCheck::ClockDrives(Bad, Error));
    Bad = Good.Written;
    Bad.PeriodS = std::numeric_limits<double>::quiet_NaN();
    TestFalse(TEXT("a period that is not a number"), McpMusicCheck::ClockDrives(Bad, Error));
    Bad = Good.Written;
    Bad.PeriodS = 0.0; // as read back when another node feeds the Period
    TestFalse(TEXT("a period fed by another node"), McpMusicCheck::ClockDrives(Bad, Error));
    TestTrue(TEXT("and the refusal says so"), Error.Contains(TEXT("fed by another node")));
    Bad = Good.Written;
    Bad.Stems[1].bLatchOnClock = false;
    TestFalse(TEXT("a gain table off the clock"), McpMusicCheck::ClockDrives(Bad, Error));
    // The proof of one graph is the proof of another only when they read back alike.
    TestTrue(TEXT("a graph reads back as itself"), McpMusicCheck::SameGraph(Good.Written, Good.Written));
    Bad = Good.Written;
    Bad.Stems[0].FadeS = 0.25;
    TestFalse(TEXT("one stem's fade apart"), McpMusicCheck::SameGraph(Good.Written, Bad));
    Bad = Good.Written;
    Bad.Notes.Add(TEXT("the clock's Period is fed by another node"));
    TestFalse(TEXT("one note apart"), McpMusicCheck::SameGraph(Good.Written, Bad));
    return true;
}

// The render audit on renders that play exactly as the model: a change to a state with other gains lands on its tick;
// a change to a state with the same gains has no landing to hear and says so instead of failing; two stems that play
// one signal leave nothing unexplained, and their gains are not read (inconclusive, no rule missed); a change of a stem
// silent about its tick is not read either. A silent render is judged by no rule but that it played nothing, and
// silence has no beat.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMusicSameMixTest, "EngineWire.Audio.Music.SameMix", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMusicSameMixTest::RunTest(const FString& Parameters)
{
    using McpMusicReadCases::Rule;
    const McpMusicCheck::FAudit Moved = McpMusicReadCases::Played(McpMusicReadCases::Make({1}, {{0.2}, {0.9}}));
    const McpMusicCheck::FRule* Landed = Rule(Moved.Checked, TEXT("transitions"));
    TestTrue(TEXT("a change of gain lands on its tick"), Landed && Landed->bPass && Landed->Detail.Contains(TEXT("landed at the tick")));
    const McpMusicCheck::FAudit Same = McpMusicReadCases::Played(McpMusicReadCases::Make({1}, {{0.5}, {0.5}}));
    const McpMusicCheck::FRule* Unheard = Rule(Same.Checked, TEXT("transitions"));
    TestTrue(TEXT("a change of state with the same gains is not scored"), Unheard && Unheard->bPass && Unheard->Detail.Contains(TEXT("no audible change to measure")));
    const McpMusicCheck::FAudit Twin = McpMusicReadCases::Played(McpMusicReadCases::Make({1, 1}, {{0.5, 0.5}, {0.2, 0.2}}));
    TestTrue(FString::Printf(TEXT("one signal twice is explained (%.4f left)"), Twin.ResidualShare), Twin.ResidualShare <= 0.01);
    const McpMusicCheck::FRule* Gains = Rule(Twin.Checked, TEXT("gains"));
    TestTrue(TEXT("and its gains are said not to be read"), Gains && Gains->Detail.Contains(TEXT("stems play one signal")));
    TestTrue(TEXT("which is inconclusive, not a failure"), Gains && Gains->bInconclusive && !Gains->bPass);
    TestEqual(TEXT("so the twin's audit misses no rule"), Twin.Checked.Failed, 0);
    // A change that moves only a stem silent about its tick (its last second and its first, where it loops back): every
    // landing sounds alike, so the landing is not read, rather than read at the first shift tried and failed.
    McpMusicReadCases::FCase Rest = McpMusicReadCases::Make({1, 2}, {{1.0, 0.0}, {1.0, 1.0}});
    for (int32 N = 0; N < Rest.Score.Stems[1].Frames; ++N)
    {
        Rest.Score.Stems[1].Left[N] = N < 48000 || N >= 144000 ? 0.f : Rest.Score.Stems[1].Left[N];
    }
    Rest.Score.Stems[1].Right = Rest.Score.Stems[1].Left;
    const McpMusicCheck::FAudit Resting = McpMusicReadCases::Played(Rest);
    const McpMusicCheck::FRule* Unread = Rule(Resting.Checked, TEXT("transitions"));
    TestTrue(TEXT("a change on a silent stem is not read"), Unread && Unread->bInconclusive && Unread->Detail.Contains(TEXT("not read")));
    TestFalse(TEXT("and not read as a landing off its tick"), Unread && Unread->Detail.Contains(TEXT("-240 ms")));
    TestEqual(TEXT("so it misses no rule"), Resting.Checked.Failed, 0);
    const McpMusicReadCases::FCase Quiet = McpMusicReadCases::Make({1}, {{0.5}, {0.9}});
    int32 Frames = 0;
    const TArray<McpMusicCheck::FRequest> Requests = McpMusicCheck::Schedule(Quiet.Score, 480, Frames);
    TArray<float> Silence;
    Silence.SetNumZeroed(Frames);
    const McpMusicCheck::FAudit Silent = McpMusicCheck::Audit(Quiet.Written, Quiet.Score, 480, Requests, Silence, Silence);
    TestTrue(TEXT("a silent render is judged by no rule but played"), Silent.Checked.Rules.Num() == 1 && Rule(Silent.Checked, TEXT("played")) && Silent.Checked.Failed == 1);
    TestFalse(TEXT("silence has no beat"), McpBeatTrack::Track(Silence, 48000.0).bValid);
    return true;
}
#endif
