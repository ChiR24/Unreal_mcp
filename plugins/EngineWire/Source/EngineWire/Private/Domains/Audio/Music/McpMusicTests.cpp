// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/McpBeatTrack.h"
#include "Domains/Audio/Music/McpMusicCheck.h"
#include "Domains/Audio/Music/McpMusicSteps.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace McpMusicTestCases
{
// A groove of known tempo and downbeat: kick on beats 1 and 3, snare on 2 and 4, hats on the eighths, a bass note per
// beat on the bar's root and a held chord, both changing every bar (a four-bar progression).
TArray<float> Groove(double Bpm, double Offset, double Seconds, double Rate)
{
    FRandomStream Noise(7);
    const int32 N = FMath::RoundToInt(Seconds * Rate);
    TArray<float> X;
    X.Init(0.f, N);
    const double P = 60.0 / Bpm, Bar = 4.0 * P;
    const double Roots[4] = {55.0, 43.65, 49.0, 41.2};
    const double Chords[4][3] = {{220.0, 277.2, 329.6}, {174.6, 220.0, 261.6}, {196.0, 246.9, 293.7}, {164.8, 207.7, 246.9}};
    for (int32 K = 0; Offset + K * P < Seconds; ++K)
    {
        const int32 Beat = K % 4, BarIndex = K / 4, S0 = FMath::RoundToInt((Offset + K * P) * Rate);
        for (int32 M = 0; M < FMath::RoundToInt(0.25 * Rate) && S0 + M < N; ++M)
        {
            const double T = M / Rate;
            if (Beat == 0 || Beat == 2)
            {
                X[S0 + M] += float(0.8 * FMath::Exp(-T * 12.0) * FMath::Sin(2.0 * PI * (50.0 * T + 70.0 * (1.0 - FMath::Exp(-T * 30.0)) / 30.0)));
            }
            else
            {
                X[S0 + M] += float(0.4 * FMath::Exp(-T * 25.0) * (0.7 * Noise.FRandRange(-1.f, 1.f) + 0.3 * FMath::Sin(2.0 * PI * 190.0 * T)));
            }
            X[S0 + M] += float(0.15 * FMath::Exp(-T * 6.0) * FMath::Sin(2.0 * PI * Roots[BarIndex % 4] * T) * FMath::Min(1.0, T / 0.01));
        }
        for (int32 H = 0; H < 2; ++H)
        {
            const int32 Sh = FMath::RoundToInt((Offset + K * P + H * P / 2) * Rate);
            double Previous = 0.0;
            for (int32 M = 0; M < FMath::RoundToInt(0.05 * Rate) && Sh + M < N; ++M)
            {
                const double W = Noise.FRandRange(-1.f, 1.f);
                X[Sh + M] += float(0.08 * FMath::Exp(-M / Rate * 80.0) * (W - Previous));
                Previous = W;
            }
        }
    }
    for (int32 M = 0; M < N; ++M)
    {
        const double T = M / Rate;
        int32 B = FMath::FloorToInt((T - Offset) / Bar);
        B = ((B % 4) + 4) % 4;
        X[M] += float(0.03 * (FMath::Sin(2.0 * PI * Chords[B][0] * T) + FMath::Sin(2.0 * PI * Chords[B][1] * T) + FMath::Sin(2.0 * PI * Chords[B][2] * T)));
    }
    return X;
}
} // namespace McpMusicTestCases

// Ellis's tracker on grooves of known tempo and downbeat: the tempo from the beats within 0.01%, the first downbeat
// within 2 ms (the attack refinement), at tempos from 97 to 150 BPM and offsets off the frame grid.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBeatTrackTest, "EngineWire.Audio.Music.BeatTrack", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpBeatTrackTest::RunTest(const FString& Parameters)
{
    const double Rate = 48000.0;
    const double Cases[][2] = {{97.3, 0.137}, {120.0, 0.0}, {128.0, 0.5}, {140.0, 0.05}, {110.0, 0.0}};
    for (const auto& Case : Cases)
    {
        const McpBeatTrack::FBeats Beats = McpBeatTrack::Track(McpMusicTestCases::Groove(Case[0], Case[1], 30.0, Rate), Rate);
        TestTrue(FString::Printf(TEXT("%.1f BPM: tracked"), Case[0]), Beats.bValid);
        TestTrue(FString::Printf(TEXT("%.1f BPM: tempo %.4f within 0.01%%"), Case[0], Beats.Bpm), FMath::Abs(Beats.Bpm / Case[0] - 1.0) <= 1e-4);
        TestTrue(FString::Printf(TEXT("%.1f BPM: first downbeat %.4f s within 2 ms of %.4f"), Case[0], Beats.FirstDownbeatS, Case[1]), FMath::Abs(Beats.FirstDownbeatS - Case[1]) <= 0.002);
    }
    return true;
}

// The model check on a written graph that is right, and on three that are not, each refuted with its counterexample:
// a stem whose gain table is short (a state it never reaches), a stem latched on no clock (a request never lands), and
// a clock period off the quantum (the loops drift), and one stem whose fade is cut short; loud stems miss only the
// advisory headroom bound.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMusicModelCheckTest, "EngineWire.Audio.Music.ModelCheck", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMusicModelCheckTest::RunTest(const FString& Parameters)
{
    McpMusicScore::FScore Score;
    Score.SampleRate = 48000.0;
    Score.BeatsPerBar = 4;
    Score.QuantumBeats = 4;
    Score.FadeBeats = 1.0;
    Score.BarFrames = 96000.0; // 120 BPM
    for (int32 I = 0; I < 3; ++I)
    {
        McpMusicScore::FStem Stem;
        Stem.Path = FString::Printf(TEXT("/Game/T/Stem%d.Stem%d"), I, I);
        Stem.Frames = 8 * 96000;
        Stem.LoopFrames = 8 * 96000;
        Stem.LoopBars = 8;
        Stem.PeakLinear = 0.25;
        Score.Stems.Add(Stem);
    }
    Score.States = {{TEXT("Calm"), {1.0, 0.0, 0.0}}, {TEXT("Tense"), {1.0, 1.0, 0.0}}, {TEXT("Combat"), {0.7, 1.0, 1.0}}};
    McpMusicCheck::FWritten Good;
    Good.bStereo = true;
    Good.bOneShot = false;
    Good.bHasState = true;
    Good.bClockOnPlay = true;
    Good.Clocks = 1;
    Good.PeriodS = 2.0;
    for (int32 I = 0; I < 3; ++I)
    {
        McpMusicCheck::FWrittenStem Stem;
        Stem.WavePath = Score.Stems[I].Path;
        Stem.bPlayOnPlay = Stem.bLoop = Stem.bMaintainSync = Stem.bIndexFromState = Stem.bLatchOnClock = Stem.bLeft = Stem.bRight = true;
        Stem.StartTimeS = Stem.LoopStartS = 0.5 / 48000.0;
        Stem.LoopDurationS = 16.0;
        Stem.FadeS = 0.5;
        for (const McpMusicScore::FState& State : Score.States)
        {
            Stem.Gains.Add(State.Gains[I]);
        }
        Good.Stems.Add(Stem);
    }
    auto Rule = [](const McpMusicCheck::FChecked& Checked, const TCHAR* Name) -> const McpMusicCheck::FRule*
    { return Checked.Rules.FindByPredicate([&](const McpMusicCheck::FRule& Each) { return Each.Name == Name; }); };
    const McpMusicCheck::FChecked Pass = McpMusicCheck::ModelCheck(Good, Score, 480);
    TestEqual(TEXT("the right graph passes every rule"), Pass.Failed, 0);
    for (const McpMusicCheck::FRule& Each : Pass.Rules)
    {
        TestTrue(FString::Printf(TEXT("%s: %s"), *Each.Name, *Each.Detail), Each.bPass);
    }

    // Stems mastered to -3 dBFS: Combat's worst case (every peak at once) runs past full scale, which the stems' levels
    // make, not the graph: the rule is advisory, reported, and the verdict stands.
    McpMusicScore::FScore Loud = Score;
    for (McpMusicScore::FStem& Stem : Loud.Stems)
    {
        Stem.PeakLinear = 0.708;
    }
    const McpMusicCheck::FChecked LoudChecked = McpMusicCheck::ModelCheck(Good, Loud, 480);
    const McpMusicCheck::FRule* Headroom = Rule(LoudChecked, TEXT("headroom"));
    TestTrue(TEXT("a loud worst case misses the advisory headroom rule"), Headroom && Headroom->bAdvisory && !Headroom->bPass);
    TestTrue(TEXT("and fails no rule that proves the score"), LoudChecked.Failed == 0 && LoudChecked.Advised == 1);

    McpMusicCheck::FWritten Short = Good;
    Short.Stems[2].Gains.SetNum(2); // no gain for Combat: the stem keeps its last value
    const McpMusicCheck::FChecked ShortChecked = McpMusicCheck::ModelCheck(Short, Score, 480);
    const McpMusicCheck::FRule* Response = Rule(ShortChecked, TEXT("response"));
    TestTrue(TEXT("a short gain table refutes response"), Response && !Response->bPass && Response->Detail.Contains(TEXT("Combat")));
    const McpMusicCheck::FRule* Reach = Rule(ShortChecked, TEXT("reach"));
    TestTrue(TEXT("and Combat is unreachable"), Reach && !Reach->bPass && Reach->Detail.Contains(TEXT("Combat")));

    // set_music_state and play_adaptive_music hold a state to the rows every gain table State selects holds.
    TestEqual(TEXT("three states read back as three"), McpMusicCheck::StateCount(Good), 3);
    TestEqual(TEXT("a stem with two rows leaves two"), McpMusicCheck::StateCount(Short), 2);
    auto Accepts = [](const McpMusicCheck::FWritten& Written, double State)
    {
        const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
        Payload->SetNumberField(TEXT("state"), State);
        int32 Read = INDEX_NONE;
        FString Error;
        return McpMusicSteps::ReadState(Payload, Written, Read, Error) && Read == int32(State);
    };
    TestTrue(TEXT("Combat (2) is a state"), Accepts(Good, 2.0));
    TestFalse(TEXT("3 is past the score's states"), Accepts(Good, 3.0));
    TestFalse(TEXT("-1 is no state"), Accepts(Good, -1.0));
    TestFalse(TEXT("1.5 is no index"), Accepts(Good, 1.5));
    TestFalse(TEXT("Combat is past a short table's rows"), Accepts(Short, 2.0));

    McpMusicCheck::FWritten Unclocked = Good;
    Unclocked.Stems[1].bLatchOnClock = false;
    const McpMusicCheck::FChecked UnclockedChecked = McpMusicCheck::ModelCheck(Unclocked, Score, 480);
    const McpMusicCheck::FRule* Never = Rule(UnclockedChecked, TEXT("response"));
    TestTrue(TEXT("a stem on no clock refutes response"), Never && !Never->bPass);

    McpMusicCheck::FWritten Drifting = Good;
    Drifting.PeriodS = 2.001;
    const McpMusicCheck::FChecked DriftChecked = McpMusicCheck::ModelCheck(Drifting, Score, 480);
    const McpMusicCheck::FRule* Lock = Rule(DriftChecked, TEXT("phase-lock"));
    TestTrue(TEXT("a clock 1 ms a bar slow drifts off the loops"), Lock && !Lock->bPass);

    McpMusicCheck::FWritten Clipped = Good;
    Clipped.Stems[0].FadeS = 0.1; // the other stems still fade as the score asks
    const McpMusicCheck::FChecked ClippedChecked = McpMusicCheck::ModelCheck(Clipped, Score, 480);
    const McpMusicCheck::FRule* Fade = Rule(ClippedChecked, TEXT("fade"));
    TestTrue(TEXT("one stem's short fade fails the fade rule"), Fade && !Fade->bPass && Fade->Detail.Contains(TEXT("0.100")));
    return true;
}
// A rule that does not count as a miss says so in the reply, and the message counts it apart: an advisory rule missed
// leaves the verdict pass, an inconclusive one makes it inconclusive (never pass), and a miss makes it fail.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMusicProofReplyTest, "EngineWire.Audio.Music.ProofReply", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMusicProofReplyTest::RunTest(const FString& Parameters)
{
    McpMusicSteps::FPlayed Played;
    Played.Audit.Checked.Add(TEXT("residual"), true, TEXT("explained"));
    Played.Audit.Checked.Advise(TEXT("headroom"), false, TEXT("peak -0.3 dBFS"));
    TestEqual(TEXT("an advisory rule missed leaves the proof passed"), FString(McpMusicSteps::ProofVerdict(Played)), FString(TEXT("pass")));
    Played.Audit.Checked.AddInconclusive(TEXT("gains"), TEXT("inconclusive: no window reads a stem's gain"));
    TestEqual(TEXT("no rule that proves the score missed"), Played.Audit.Checked.Failed, 0);
    const TArray<TSharedPtr<FJsonValue>> Rules = McpMusicSteps::RulesJson(Played.Audit.Checked.Rules);
    TestTrue(TEXT("a proving rule carries no flag"), Rules.Num() == 3 && !Rules[0]->AsObject()->HasField(TEXT("advisory")) && !Rules[0]->AsObject()->HasField(TEXT("inconclusive")));
    TestTrue(TEXT("the advisory rule says so"), Rules.Num() == 3 && Rules[1]->AsObject()->GetBoolField(TEXT("advisory")));
    TestTrue(TEXT("the inconclusive rule says so, and did not pass"), Rules.Num() == 3 && Rules[2]->AsObject()->GetBoolField(TEXT("inconclusive")) && !Rules[2]->AsObject()->GetBoolField(TEXT("pass")));
    TestEqual(TEXT("the message counts them apart"), McpMusicSteps::MissedText(Played), FString(TEXT("(0 rules missed; 1 advisory missed; 1 inconclusive)")));
    TestEqual(TEXT("a rule not measured and none missed: inconclusive, not pass"), FString(McpMusicSteps::ProofVerdict(Played)), FString(TEXT("inconclusive")));
    Played.Model.Add(TEXT("reach"), false, TEXT("a state never reached"));
    TestEqual(TEXT("a rule missed fails the proof"), FString(McpMusicSteps::ProofVerdict(Played)), FString(TEXT("fail")));
    return true;
}

#if MCP_HAS_MUSIC_GRAPH
// The timing a score was compiled with, kept with its asset, is what it plays on: a score compiled in 3 with phrases of
// two bars plays in 3 on 6-beat quanta when the call names none, and the call that names that timing again is let
// through; one that names another meter or quantum, or a clock that no longer ticks the quantum, is refused. A score
// with none kept plays on the request's (4 beats on bar quanta by default).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMusicKeptTimingTest, "EngineWire.Audio.Music.KeptTiming", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpMusicKeptTimingTest::RunTest(const FString& Parameters)
{
    UPackage* Package = CreatePackage(*MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Temp/EngineWireMusicTimingTest")).ToString());
    UMetaSoundSource* Sound = NewObject<UMetaSoundSource>(Package, TEXT("MS_Timing"), RF_Transient);
    const auto Ask = [](const TCHAR* Json)
    {
        TSharedPtr<FJsonObject> Out;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Out);
        return Out;
    };
    McpMusicScore::FScore Played;
    FString Error;
    TestTrue(TEXT("none kept: the request's timing"), McpMusicSteps::PlayTiming(*Sound, Ask(TEXT("{}")), 2.0, Played, Error));
    TestTrue(TEXT("none kept: 4 beats on bar quanta"), Played.BeatsPerBar == 4 && Played.QuantumBeats == 4);
    McpMusicScore::FScore Score;
    Score.BeatsPerBar = 3;
    Score.QuantumBeats = 6;
    Score.PhraseBars = 2; // as ReadQuantum reads the compile's phraseBars
    Score.SampleRate = 48000.0;
    Score.BarFrames = 72000.0; // 120 BPM in 3: a 1.5 s bar, a 3 s quantum
    McpMusicSteps::KeepTiming(*Sound, Ask(TEXT("{\"beatsPerBar\": 3, \"quantum\": \"Phrase\", \"phraseBars\": 2}")), Score);
    Played = McpMusicScore::FScore();
    TestTrue(TEXT("kept: plays as compiled"), McpMusicSteps::PlayTiming(*Sound, Ask(TEXT("{}")), 3.0, Played, Error));
    TestTrue(TEXT("kept: in 3 on 6-beat quanta"), Played.BeatsPerBar == 3 && Played.QuantumBeats == 6);
    TestTrue(TEXT("the compiled quantum named again"), McpMusicSteps::PlayTiming(*Sound, Ask(TEXT("{\"quantum\": \"phrase\", \"phraseBars\": 2}")), 3.0, Played, Error));
    TestFalse(TEXT("another meter is refused"), McpMusicSteps::PlayTiming(*Sound, Ask(TEXT("{\"beatsPerBar\": 4}")), 3.0, Played, Error));
    TestTrue(TEXT("and the refusal names the compiled timing"), Error.Contains(TEXT("compiled in 3 with 6-beat quanta")));
    TestFalse(TEXT("another quantum is refused"), McpMusicSteps::PlayTiming(*Sound, Ask(TEXT("{\"quantum\": \"bar\"}")), 3.0, Played, Error));
    TestFalse(TEXT("a clock off the kept quantum is refused"), McpMusicSteps::PlayTiming(*Sound, Ask(TEXT("{}")), 2.0, Played, Error));
    TestTrue(TEXT("and the refusal says the graph changed"), Error.Contains(TEXT("its graph changed since")));
    Sound->MarkAsGarbage();
    Package->MarkAsGarbage();
    return true;
}
#endif
#endif
