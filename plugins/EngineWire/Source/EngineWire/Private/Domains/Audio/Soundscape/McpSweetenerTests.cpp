// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Soundscape/McpSweeteners.h"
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
    double WorstZ = 0.0;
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
            WorstZ = FMath::Max(WorstZ, FMath::Abs(Both - Ticks * 0.0625) / FMath::Sqrt(Ticks * 0.0625 * (1.0 - 0.0625)));
        }
    }
    const McpMusicCheck::FChecked Checked = McpSweeteners::Statistics(Written, Spec, Three, 0.5);
    const McpMusicCheck::FRule* Independence = Checked.Rules.FindByPredicate([](const McpMusicCheck::FRule& Rule) { return Rule.Name == TEXT("independence"); });
    TestTrue(TEXT("coincidences counted from the fired ticks as from the draws"),
             Independence && Independence->Detail.Contains(FString::Printf(TEXT("worst pair %.2f standard deviations"), WorstZ)));
#endif
    return true;
}
#endif
