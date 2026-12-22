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
	// The windowed solve against the sum over every segment: 240 segments over half a minute, after 1.5 s of silence and
	// with unmarked pauses, one bilabial boosted as the closure rule leaves it; at the default weak dominance and at 0,
	// where a curve in a pause is the ratio of far tails alone.
	for (const double Weak : {0.05, 0.0})
	{
		TArray<FSegment> Line;
		TArray<int32> Said;
		double At = 1.5;
		for (int32 W = 0; W < 40; ++W)
		{
			for (const TCHAR* Phoneme : {TEXT("S"), TEXT("UW1"), TEXT("P"), TEXT("AA1"), TEXT("M"), TEXT("OW2")})
			{
				Line.Add({Phoneme, At, At + 0.08});
				Said.Add(VisemeOf(Visemes, Phoneme));
				At += 0.08;
			}
			At += W % 5 == 4 ? 0.8 : 0.0;
		}
		TArray<FString> Curves;
		for (const FViseme& V : Visemes) for (const TPair<FString, float>& T : V.Target) Curves.AddUnique(T.Key);
		FActing Wide;
		Wide.Weak = Weak;
		const int32 Frames = FMath::CeilToInt((At + 1.0) * Wide.FrameRate) + 1;
		TArray<double> Boost;
		Boost.Init(1.0, Line.Num());
		Boost[2] = 4.0;
		TArray<TArray<float>> F, G;
		SolveSpeech(Line, Said, Visemes, Curves, Curves.Num(), Frames, Boost, Wide, F, G);
		double Worst = 0.0;
		for (int32 P = 0; P < Curves.Num(); ++P)
			for (int32 Fr = 0; Fr < Frames; ++Fr)
			{
				double Num = 0.0, Den = 0.0, Strong = 0.0;
				for (int32 S = 0; S < Line.Num(); ++S)
				{
					const FViseme& V = Visemes[Said[S]];
					const float* Target = V.Target.Find(Curves[P]);
					const double Tau = Fr / Wide.FrameRate - 0.5 * (Line[S].Start + Line[S].End);
					const double D = (Target ? V.Alpha * Boost[S] : Wide.Weak) * FMath::Exp(-(Tau < 0.0 ? V.Anticipation : V.Carryover) * FMath::Pow(FMath::Abs(Tau), Wide.Exponent));
					Num += D * (Target ? *Target : 0.0);
					Den += D;
					Strong += Target ? D : 0.0;
				}
				Worst = FMath::Max(Worst, FMath::Abs((Den > 0.0 ? Num / Den : 0.0) - F[P][Fr]));
				Worst = FMath::Max(Worst, FMath::Abs((Den > 0.0 ? Strong / Den : 0.0) - G[P][Fr]));
			}
		TestTrue(FString::Printf(TEXT("the windowed solve is the sum over every segment within 1e-6 (weak %.2f: off by %.2g)"), Weak, Worst), Worst <= 1e-6);
	}
	// The take's bound, and a time far outside it held as a frame rather than overflowing one.
	TestTrue(TEXT("a ten-minute take is baked"), TakeRefusal(MaxActingSeconds).IsEmpty());
	TestFalse(TEXT("one of 601 s is refused"), TakeRefusal(601.0).IsEmpty());
	TestFalse(TEXT("so is one of 1e300 s"), TakeRefusal(1e300).IsEmpty());
	TestEqual(TEXT("1e300 s is the last frame"), FrameAt(1e300, MaxActingFrameRate, EFrameRound::Up, 1, 100), 100);
	TestEqual(TEXT("-1e300 s is the first"), FrameAt(-1e300, MaxActingFrameRate, EFrameRound::Nearest, 0, 100), 0);
	return true;
}
#endif
