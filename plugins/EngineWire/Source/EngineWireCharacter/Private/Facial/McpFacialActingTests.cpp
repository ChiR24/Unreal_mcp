// Copyright (c) 2025 EngineWire Contributors

#include "Facial/McpFacialActing.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFacialActingTest, "EngineWire.Character.FacialActing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// "soup" (S UW P) or "papa" (P AA P AA), each segment Step long, then silence.
McpFacial::FTake FaSoup(double Step, double Weak, bool bEnforce, McpFacial::FActingReport& Report, bool bPapa = false)
{
	using namespace McpFacial;
	const TArray<FViseme> Visemes = DefaultVisemes();
	const TArray<const TCHAR*> Said = bPapa ? TArray<const TCHAR*>{TEXT("AA"), TEXT("P"), TEXT("AA1"), TEXT("P"), TEXT("AA")} : TArray<const TCHAR*>{TEXT("S"), TEXT("UW1"), TEXT("P")};
	TArray<FSegment> Segments;
	for (int32 I = 0; I < Said.Num(); ++I) Segments.Add({Said[I], 0.1 + I * Step, 0.1 + (I + 1) * Step});
	Segments.Add({TEXT("sil"), Segments.Last().End, Segments.Last().End + 0.4});
	const double Step2 = Segments.Last().End - 0.5;
	TArray<int32> Viseme;
	for (const FSegment& S : Segments) Viseme.Add(VisemeOf(Visemes, S.Phoneme));
	FActing O;
	O.Weak = Weak;
	O.bEnforceClosure = bEnforce;
	O.BlinksPerMinute = 0;
	O.FrameRate = 120.0;
	return BakeActing(Segments, Viseme, Visemes, {}, Step2 + 0.6, O, Report);
}
} // namespace

bool FMcpFacialActingTest::RunTest(const FString& Parameters)
{
	using namespace McpFacial;
	const TArray<FViseme> Visemes = DefaultVisemes();
	TestEqual(TEXT("fifteen visemes"), Visemes.Num(), 15);
	TestEqual(TEXT("B is a bilabial"), Visemes[VisemeOf(Visemes, TEXT("B"))].Name, FString(TEXT("PP")));
	TestEqual(TEXT("stress digits are ignored"), Visemes[VisemeOf(Visemes, TEXT("OW2"))].Name, FString(TEXT("oh")));
	TestEqual(TEXT("an unknown phoneme is refused"), VisemeOf(Visemes, TEXT("QX")), INDEX_NONE);
	FActingReport Slow, Free, Step;
	FaSoup(0.12, 0.05, true, Slow);
	TestTrue(FString::Printf(TEXT("the /s/ of soup already rounds for the /u/ (%.2f of its rounding)"), Slow.Anticipation), Slow.Rounded == 1 && Slow.Anticipation > 0.2);
	FaSoup(0.12, 1.0, true, Step);
	TestTrue(FString::Printf(TEXT("with the free lips held as strongly as the set ones, less carries (%.2f < %.2f)"), Step.Anticipation, Slow.Anticipation), Step.Anticipation < Slow.Anticipation);
	TestTrue(TEXT("the /p/ closes at a normal rate"), Slow.Bilabials == 1 && Slow.Closed == 1);
	// "papa" said very fast: the open vowels hold the jaw down through the /p/s, the plain model never brings it up
	// to close the lips; the closure rule doubles their dominance until they close.
	FActingReport Fast, Unforced;
	FaSoup(0.04, 0.05, false, Unforced, true);
	FaSoup(0.04, 0.05, true, Fast, true);
	TestTrue(FString::Printf(TEXT("a very fast papa undershoots without the closure rule (%d of %d closed)"), Unforced.Closed, Unforced.Bilabials), Unforced.Bilabials == 2 && Unforced.Closed < 2);
	TestTrue(FString::Printf(TEXT("and closes with it (%d of %d, %d boosts)"), Fast.Closed, Fast.Bilabials, Fast.Boosted), Fast.Closed == 2 && Fast.Boosted > 0);
	// Layers: a smile held under the speech adds to the free curves, the set ones stay the speech's.
	FLayer Smile;
	Smile.Curves.Add(TEXT("mouthSmileLeft"), 0.6f);
	Smile.Curves.Add(TEXT("jawOpen"), 0.5f);
	Smile.Start = 0.0;
	Smile.End = 2.0;
	FActing O;
	O.BlinksPerMinute = 20;
	FActingReport R;
	const TArray<FSegment> Ah = {{TEXT("AA"), 0.5, 1.0}};
	const FTake Take = BakeActing(Ah, {VisemeOf(Visemes, TEXT("AA"))}, Visemes, {Smile}, 4.0, O, R);
	const FTrack* SmileT = Take.Tracks.FindByPredicate([](const FTrack& T) { return T.Name == TEXT("mouthSmileLeft"); });
	const FTrack* Jaw = Take.Tracks.FindByPredicate([](const FTrack& T) { return T.Name == TEXT("jawOpen"); });
	TestTrue(TEXT("the smile layer holds"), SmileT && FMath::IsNearlyEqual(SmileT->Values[30], 0.6f, 1e-3f));
	TestTrue(FString::Printf(TEXT("at the vowel's centre the jaw is the speech's (%.2f)"), Jaw ? Jaw->Values[23] : -1.f), Jaw && FMath::Abs(Jaw->Values[23] - 0.6f) < 0.08f);
	TestTrue(TEXT("blinks come at about the conversational rate"), R.Blinks >= 1 && R.Blinks <= 4);
	return true;
}
#endif
