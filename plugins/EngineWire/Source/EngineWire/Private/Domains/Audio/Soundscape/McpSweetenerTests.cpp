// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Soundscape/McpSweeteners.h"
#include "Domains/Audio/Soundscape/McpSweetenerSteps.h"
#include "Dom/JsonObject.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

#include <cmath>

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSweetenerMathTest, "EngineWire.Audio.Sweeteners.Math", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpSweetenerMathTest::RunTest(const FString& Parameters)
{
    // Q(1, x) = exp(-x); Q(1/2, x) = erfc(sqrt x); the chi-square of 4 degrees of freedom at 9.488 has tail 0.05.
    for (const double X : {0.1, 1.0, 3.0, 12.0})
    {
        TestTrue(FString::Printf(TEXT("Q(1, %.1f)"), X), FMath::IsNearlyEqual(McpSweeteners::GammaQ(1.0, X), FMath::Exp(-X), 1e-12));
        TestTrue(FString::Printf(TEXT("Q(1/2, %.1f)"), X), FMath::IsNearlyEqual(McpSweeteners::GammaQ(0.5, X), std::erfc(FMath::Sqrt(X)), 1e-10));
    }
    TestTrue(TEXT("chi-square(4) at 9.488"), FMath::IsNearlyEqual(McpSweeteners::GammaQ(2.0, 9.488 / 2.0), 0.05, 1e-4));
    // Wilson's interval of 10 in 100 at z 1.96 is [0.0552, 0.1744].
    double Low = 0.0, High = 0.0;
    McpSweeteners::Wilson(10, 100, 1.96, Low, High);
    TestTrue(TEXT("Wilson low"), FMath::IsNearlyEqual(Low, 0.0552, 1e-4));
    TestTrue(TEXT("Wilson high"), FMath::IsNearlyEqual(High, 0.1744, 1e-4));
    // The engine clamps the no-repeat order to half the one-shots, and none for two or fewer.
    TestEqual(TEXT("order -1 of 6"), McpSweeteners::EffectiveNoRepeats(-1, 6), 3);
    TestEqual(TEXT("order 5 of 6"), McpSweeteners::EffectiveNoRepeats(5, 6), 3);
    TestEqual(TEXT("order 1 of 3"), McpSweeteners::EffectiveNoRepeats(1, 3), 1);
    TestEqual(TEXT("order 1 of 2"), McpSweeteners::EffectiveNoRepeats(1, 2), 0);
    const TArray<int32> Seeds = McpSweeteners::Seeds(7, 32);
    TSet<int32> Distinct(Seeds);
    TestEqual(TEXT("32 distinct seeds"), Distinct.Num(), 32);
    TestTrue(TEXT("none negative"), Seeds.FindByPredicate([](int32 S) { return S < 0; }) == nullptr);
    TestTrue(TEXT("the same from the same base"), McpSweeteners::Seeds(7, 32) == Seeds);
#if MCP_HAS_SWEETENERS
    // The engine's coin and picker: the rate of a quarter, and no one-shot twice within its order of two.
    McpSweeteners::FWritten Written;
    Written.Probability = 0.25;
    Written.NoRepeats = 2;
    const TArray<int32> Drawn = McpSweeteners::Draws(Written, 5, Seeds[0], 100000);
    int32 Heads = 0, Repeats = 0;
    TArray<int32> Picks;
    for (const int32 Each : Drawn)
    {
        if (Each != INDEX_NONE)
        {
            ++Heads;
            Repeats += (Picks.Num() >= 1 && Picks.Last() == Each) || (Picks.Num() >= 2 && Picks[Picks.Num() - 2] == Each) ? 1 : 0;
            Picks.Add(Each);
        }
    }
    McpSweeteners::Wilson(Heads, Drawn.Num(), 3.29, Low, High);
    TestTrue(TEXT("p inside the interval of the draws"), Low <= 0.25 && 0.25 <= High);
    TestEqual(TEXT("no repeat within two picks"), Repeats, 0);
    TestTrue(TEXT("replayed alike"), McpSweeteners::Draws(Written, 5, Seeds[0], 1000) == TArray<int32>(Drawn.GetData(), 1000));

    // The statistics keep each replay only as the ticks it fired on (a bit a tick): the emitters' coincidences counted
    // from those bits are the ones their draws give, over a replay that ends part way through a word.
    Written.PeriodS = 0.25;
    McpSweeteners::FSpec Spec;
    Spec.Sounds.SetNum(5);
    const TArray<int32> Three = {Seeds[0], Seeds[1], Seeds[2]};
    const int32 Ticks = 7200; // half an hour of quarter-second ticks
    int32 Fewest = MAX_int32, Most = 0;
    for (int32 A = 0; A < Three.Num(); ++A)
    {
        for (int32 B = A + 1; B < Three.Num(); ++B)
        {
            const TArray<int32> First = McpSweeteners::Draws(Written, 5, Three[A], Ticks), Second = McpSweeteners::Draws(Written, 5, Three[B], Ticks);
            int32 Both = 0;
            for (int32 T = 0; T < Ticks; ++T)
            {
                Both += First[T] != INDEX_NONE && Second[T] != INDEX_NONE ? 1 : 0;
            }
            Fewest = FMath::Min(Fewest, Both);
            Most = FMath::Max(Most, Both);
        }
    }
    const McpSweeteners::FRules Checked = McpSweeteners::Statistics(Written, Spec, Three, 0.5);
    const McpMusicCheck::FRule* Independence = Checked.Rules.FindByPredicate([](const McpMusicCheck::FRule& Rule) { return Rule.Name == TEXT("independence"); });
    TestTrue(TEXT("coincidences counted from the fired ticks as from the draws"),
             Independence && Independence->Detail.Contains(FString::Printf(TEXT("coincide %d to %d times a pair over %d ticks"), Fewest, Most, Ticks)));
    TestTrue(TEXT("independent seeds pass"), Independence && Independence->bPass);
    // The horizon is the one asked: half an hour of quarter-second ticks, said in the rate rule.
    const McpMusicCheck::FRule* Rate = Checked.Rules.FindByPredicate([](const McpMusicCheck::FRule& Rule) { return Rule.Name == TEXT("rate"); });
    TestTrue(TEXT("the horizon read is reported"), Rate && Rate->Detail.Contains(TEXT("over 7200 ticks (0.500 hours)")));
#endif
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSweetenerTailsTest, "EngineWire.Audio.Sweeteners.Tails", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpSweetenerTailsTest::RunTest(const FString& Parameters)
{
    // Binomial(10, 1/2): P(X >= 8) = P(X <= 2) = 56 / 1024; P(X <= 0) = (1 - p)^n, kept to its digits however small.
    TestTrue(TEXT("P(X >= 8)"), FMath::IsNearlyEqual(McpSweeteners::BinomialAtLeast(10, 0.5, 8), 56.0 / 1024.0, 1e-12));
    TestTrue(TEXT("P(X <= 2)"), FMath::IsNearlyEqual(McpSweeteners::BinomialAtMost(10, 0.5, 2), 56.0 / 1024.0, 1e-12));
    // 400 thousand draws at 1e-3: (1 - p)^n is about 1e-174, far below where 1 - P(X >= 1) has any digits left.
    TestTrue(TEXT("P(X <= 0) of 400 thousand at 1e-3"), FMath::IsNearlyEqual(McpSweeteners::BinomialAtMost(400000, 1e-3, 0) / FMath::Exp(400000.0 * std::log1p(-1e-3)), 1.0, 1e-6));
    TestEqual(TEXT("P(X >= 0)"), McpSweeteners::BinomialAtLeast(5, 0.3, 0), 1.0);
    TestEqual(TEXT("P(X >= 6) of 5"), McpSweeteners::BinomialAtLeast(5, 0.3, 6), 0.0);
    // A horizon past the ticks the statistics read is refused, not shortened; one within it is read whole.
    int32 Ticks = 0;
    FString Error;
    TestFalse(TEXT("24 hours of 0.02 s ticks refused"), McpSweeteners::StatsTicks(24.0, double(0.02f), Ticks, Error));
    TestTrue(TEXT("the refusal says the most"), Error.Contains(TEXT("4000000")));
    TestTrue(TEXT("an hour of quarter-second ticks"), McpSweeteners::StatsTicks(1.0, 0.25, Ticks, Error) && Ticks == 14400);
    // Independence: one coincidence in a pair is chance (finding 805c-032's sparse case), two emitters firing together
    // on every event are not, and too few events to tell is inconclusive.
    const int32 N = 14400;
    TArray<TArray<uint64>> Fired;
    Fired.SetNum(2);
    Fired[0].Init(0, (N + 63) / 64);
    Fired[1].Init(0, (N + 63) / 64);
    for (int32 T = 0; T < 14; ++T)
    {
        Fired[0][(T * 1000) / 64] |= uint64(1) << ((T * 1000) % 64);
        Fired[1][(T * 1000 + 500) / 64] |= uint64(1) << ((T * 1000 + 500) % 64);
    }
    Fired[1][0] |= uint64(1); // one coincidence, on tick 0
    FString Detail;
    bool bRead = false;
    TestTrue(TEXT("one coincidence at p 0.001 is chance"), McpSweeteners::Independent(Fired, N, 0.001, Detail, bRead) && bRead);
    Fired[1] = Fired[0];
    const bool bTogether = McpSweeteners::Independent(Fired, N, 0.001, Detail, bRead);
    TestTrue(TEXT("emitters that always fire together are not independent"), !bTogether && bRead && !Detail.StartsWith(TEXT("inconclusive")));
    // Ten ticks at p 0.3: two emitters firing together on all three of their events would be chance one time in 20.
    TestFalse(TEXT("too few events is not a pass"), McpSweeteners::Independent(Fired, 10, 0.3, Detail, bRead));
    TestTrue(TEXT("and is not read, saying inconclusive"), !bRead && Detail.StartsWith(TEXT("inconclusive")));
    Fired.SetNum(1);
    TestTrue(TEXT("one emitter"), McpSweeteners::Independent(Fired, N, 0.001, Detail, bRead));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSweetenerSpecTest, "EngineWire.Audio.Sweeteners.Spec", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpSweetenerSpecTest::RunTest(const FString& Parameters)
{
    // Each number is refused outside its range before it is converted; a tick read back from a graph (a float) is held
    // to the range at its own precision.
    const auto Read = [](const TFunction<void(FJsonObject&)>& Fill, McpSweeteners::FSpec& Spec)
    {
        const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
        Fill(*Payload);
        FString Error, Code;
        return McpSweetenerSteps::ReadSpec(Payload, false, Spec, Error, Code);
    };
    McpSweeteners::FSpec Spec;
    TestFalse(TEXT("noRepeats past int32"), Read([](FJsonObject& P) { P.SetNumberField(TEXT("noRepeats"), 2147483648.0); }, Spec));
    TestFalse(TEXT("noRepeats 9"), Read([](FJsonObject& P) { P.SetNumberField(TEXT("noRepeats"), 9.0); }, Spec));
    TestTrue(TEXT("noRepeats -1"), Read([](FJsonObject& P) { P.SetNumberField(TEXT("noRepeats"), -1.0); }, Spec) && Spec.NoRepeats == -1);
    const auto Weights = [](const TArray<double>& Values)
    {
        return [Values](FJsonObject& P)
        {
            TArray<TSharedPtr<FJsonValue>> Array;
            for (const double Each : Values)
            {
                Array.Add(MakeShared<FJsonValueNumber>(Each));
            }
            P.SetArrayField(TEXT("weights"), Array);
        };
    };
    TestFalse(TEXT("weights past float"), Read(Weights({1e40, 1e40}), Spec));
    TestFalse(TEXT("weights all zero"), Read(Weights({0.0, 0.0}), Spec));
    TestFalse(TEXT("weights empty"), Read(Weights({}), Spec));
    TestTrue(TEXT("weights 1, 3"), Read(Weights({1.0, 3.0}), Spec) && Spec.Weights.Num() == 2);
    TestFalse(TEXT("subdivision 2.5"), Read([](FJsonObject& P) { P.SetNumberField(TEXT("bpm"), 120.0); P.SetNumberField(TEXT("subdivision"), 2.5); }, Spec));
    TestFalse(TEXT("bpm 0"), Read([](FJsonObject& P) { P.SetNumberField(TEXT("bpm"), 0.0); }, Spec));
    TestTrue(TEXT("tickSeconds 0.02"), Read([](FJsonObject& P) { P.SetNumberField(TEXT("tickSeconds"), 0.02); }, Spec));
    TestFalse(TEXT("tickSeconds 0.0199"), Read([](FJsonObject& P) { P.SetNumberField(TEXT("tickSeconds"), 0.0199); }, Spec));
    McpSweeteners::FSpec FromGraph;
    FromGraph.PeriodS = double(0.02f);
    TestTrue(TEXT("a graph's 0.02 s tick, as the float it is stored as, with the rate asked"), Read([](FJsonObject& P) { P.SetNumberField(TEXT("ratePerMinute"), 6.0); }, FromGraph));
    // An audit's spec is the graph's own unless the request sets the rate or the tick: a coin fed by another node (rate 0)
    // or out of range is read in the graph's rules, not refused; a rate the request sets is held to its range.
    FromGraph.RatePerMinute = 0.0;
    TestTrue(TEXT("the graph's own unset coin is not refused"), Read([](FJsonObject&) {}, FromGraph));
    TestFalse(TEXT("a rate of 0 asked is"), Read([](FJsonObject& P) { P.SetNumberField(TEXT("ratePerMinute"), 0.0); }, FromGraph));
    return true;
}

#if MCP_HAS_SWEETENERS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSweetenerHearTest, "EngineWire.Audio.Sweeteners.Hear", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpSweetenerHearTest::RunTest(const FString& Parameters)
{
    // Three one-shots of noise, the second the same audio as the first; the render is the prediction itself.
    McpSweeteners::FWritten Written;
    Written.PeriodS = 0.25;
    Written.Probability = 0.25;
    Written.NoRepeats = 0;
    McpSweeteners::FSpec Spec;
    FRandomStream Noise(5);
    Spec.Sounds.SetNum(3);
    for (int32 K = 0; K < 3; ++K)
    {
        McpMusicScore::FStem& Stem = Spec.Sounds[K];
        Stem.SampleRate = 48000.0;
        Stem.Path = FString::Printf(TEXT("/Game/Test/OneShot%d"), K);
        for (int32 N = 0; N < 2000; ++N)
        {
            Stem.Left.Add(K == 1 ? Spec.Sounds[0].Left[N] : Noise.FRandRange(-0.25f, 0.25f));
            Stem.Right.Add(K == 1 ? Spec.Sounds[0].Right[N] : Noise.FRandRange(-0.25f, 0.25f));
        }
    }
    const int32 Block = 256, Frames = 48000 * 10, Seed = 11;
    const TArray<McpSweeteners::FEvent> Events = McpSweeteners::Replay(Written, 3, Seed, Block, 48000.0, Frames);
    TArray<float> Left, Right;
    Left.Init(0.f, Frames);
    Right.Init(0.f, Frames);
    int32 Twins = 0;
    for (int32 E = 0; E < Events.Num(); ++E)
    {
        const McpMusicScore::FStem& Stem = Spec.Sounds[Events[E].Sound];
        const int32 End = FMath::Min3(Frames, Events[E].Frame + Stem.Left.Num(), E + 1 < Events.Num() ? Events[E + 1].Frame : Frames);
        for (int32 N = Events[E].Frame; N < End; ++N)
        {
            Left[N] = Stem.Left[N - Events[E].Frame];
            Right[N] = Stem.Right[N - Events[E].Frame];
        }
        Twins += Events[E].Sound <= 1 ? 1 : 0;
    }
    const McpSweeteners::FHeard Heard = McpSweeteners::Hear(Written, Spec, Seed, Block, Left, Right);
    TestTrue(TEXT("events placed"), Heard.Events == Events.Num() && Heard.Events > 0);
    TestEqual(TEXT("each event identified"), Heard.Identified, Heard.Events);
    // The first and second one-shots are the same audio: an event of either is ambiguous, whichever of them it predicts.
    TestEqual(TEXT("the first and second one-shots' events are ambiguous both ways"), Heard.Ambiguous, Twins);
    TestTrue(TEXT("identity passes on a render that is the prediction"), Heard.Checked.Rules.ContainsByPredicate([](const McpMusicCheck::FRule& R) { return R.Name == TEXT("identity") && R.bPass; }));
    TestTrue(TEXT("every onset matches at its tick"), Heard.Untimed == 0 && Heard.WorstOffsetFrames == 0.0 && Heard.Checked.Failed == 0);
    // The same render three frames late: each onset is found within its search, off its tick, and timing fails.
    TArray<float> LateL, LateR;
    LateL.Init(0.f, 3);
    LateR.Init(0.f, 3);
    LateL.Append(Left.GetData(), Frames - 3);
    LateR.Append(Right.GetData(), Frames - 3);
    const McpSweeteners::FHeard Late = McpSweeteners::Hear(Written, Spec, Seed, Block, LateL, LateR);
    TestTrue(TEXT("a late render is found 3 frames off, and timing fails"), Late.WorstOffsetFrames == 3.0 && Late.Untimed == 0 &&
             Late.Checked.Rules.ContainsByPredicate([](const McpMusicCheck::FRule& R) { return R.Name == TEXT("timing") && !R.bPass; }));
    // A render of only the twins' events: none is told apart, so identity is not measured, not passed.
    McpSweeteners::FSpec Twin = Spec;
    Twin.Sounds.SetNum(2);
    TArray<float> TL, TR;
    TL.Init(0.f, Frames);
    TR.Init(0.f, Frames);
    const TArray<McpSweeteners::FEvent> TwinEvents = McpSweeteners::Replay(Written, 2, Seed, Block, 48000.0, Frames);
    for (int32 E = 0; E < TwinEvents.Num(); ++E)
    {
        const McpMusicScore::FStem& Stem = Twin.Sounds[TwinEvents[E].Sound];
        const int32 End = FMath::Min3(Frames, TwinEvents[E].Frame + Stem.Left.Num(), E + 1 < TwinEvents.Num() ? TwinEvents[E + 1].Frame : Frames);
        for (int32 N = TwinEvents[E].Frame; N < End; ++N)
        {
            TL[N] = Stem.Left[N - TwinEvents[E].Frame];
            TR[N] = Stem.Right[N - TwinEvents[E].Frame];
        }
    }
    const McpSweeteners::FHeard Alike = McpSweeteners::Hear(Written, Twin, Seed, Block, TL, TR);
    const int32 IdentityAt = Alike.Checked.Rules.IndexOfByPredicate([](const McpMusicCheck::FRule& R) { return R.Name == TEXT("identity"); });
    TestTrue(TEXT("events of the same audio only"), Alike.Events > 0 && Alike.Ambiguous == Alike.Events);
    TestTrue(TEXT("identity is not measured"), IdentityAt != INDEX_NONE && Alike.Checked.Unmeasured.Contains(IdentityAt) && Alike.Checked.Failed == 0);
    // A silent render at a coin that never falls heads: nothing contradicts the replay, and nothing is measured.
    Written.Probability = 0.0;
    TArray<float> Silent;
    Silent.Init(0.f, 48000);
    const McpSweeteners::FHeard Quiet = McpSweeteners::Hear(Written, Spec, Seed, Block, Silent, Silent);
    TestEqual(TEXT("silence explained whole"), Quiet.ResidualShare, 0.0);
    const auto Rule = [&Quiet](const TCHAR* Name) { return Quiet.Checked.Rules.FindByPredicate([Name](const McpMusicCheck::FRule& R) { return R.Name == Name; }); };
    TestTrue(TEXT("residual passes"), Rule(TEXT("residual")) && Rule(TEXT("residual"))->bPass);
    TestTrue(TEXT("silence passes"), Rule(TEXT("silence")) && Rule(TEXT("silence"))->bPass);
    TestTrue(TEXT("events inconclusive"), Rule(TEXT("events")) && !Rule(TEXT("events"))->bPass && Rule(TEXT("events"))->Detail.Contains(TEXT("inconclusive")));
    TestTrue(TEXT("identity inconclusive, not misheard"), Rule(TEXT("identity")) && Rule(TEXT("identity"))->Detail.Contains(TEXT("inconclusive")));
    TestTrue(TEXT("events, identity, timing and gain not measured, and none missed"), Quiet.Checked.Unmeasured.Num() == 4 && Quiet.Checked.Failed == 0);
    // In the proof: no rule missed, four not measured, so the verdict is inconclusive and the proof does not pass.
    McpSweetenerSteps::FProof Proof;
    Proof.Heard.Add(Quiet);
    McpSweetenerSteps::Tally(Proof);
    const TSharedPtr<FJsonObject> Json = McpSweetenerSteps::ProofJson(Proof);
    TestTrue(TEXT("rulesMissed 0, inconclusive 4"), Json->GetNumberField(TEXT("rulesMissed")) == 0.0 && Json->GetNumberField(TEXT("inconclusive")) == 4.0);
    TestTrue(TEXT("verdict inconclusive, no pass"), Json->GetStringField(TEXT("verdict")) == TEXT("inconclusive") && !Json->GetBoolField(TEXT("pass")));
    const TArray<TSharedPtr<FJsonValue>>& Rules = Json->GetArrayField(TEXT("heard"))[0]->AsObject()->GetArrayField(TEXT("rules"));
    TestTrue(TEXT("the unmeasured rule is flagged"), Rules[0]->AsObject()->GetBoolField(TEXT("inconclusive")) && !Rules[4]->AsObject()->HasField(TEXT("inconclusive")));
    // A coin fed by another node (read back as -1) draws no replay: the graph's coin rule fails, and nothing is measured.
    Written.Probability = -1.0;
    McpMusicCheck::FChecked Graph;
    McpSweeteners::CheckGraph(Written, Spec, Graph);
    TestTrue(TEXT("a fed coin fails the coin rule"), Graph.Rules.ContainsByPredicate([](const McpMusicCheck::FRule& R) { return R.Name == TEXT("coin") && !R.bPass && R.Detail.Contains(TEXT("fed")); }));
    const McpSweeteners::FRules Fed = McpSweeteners::Statistics(Written, Spec, McpSweeteners::Seeds(1, 2), 0.01);
    TestTrue(TEXT("and no statistic is measured"), Fed.Unmeasured.Num() == 5 && Fed.Failed == 0);
    TestTrue(TEXT("nor anything heard but the headroom"), McpSweeteners::Hear(Written, Spec, Seed, Block, Silent, Silent).Checked.Unmeasured.Num() == 6);
    return true;
}
#endif
#endif
