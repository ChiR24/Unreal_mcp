// Copyright (c) 2025 EngineWire Contributors
//
// The co-articulation sum of McpFacialActing.h over the segments near enough to matter. A segment's dominance falls off
// exponentially from its centre, so far from a frame it adds nothing a float holds; but a curve is a ratio of sums, and
// in a pause, or before the first segment, every term is a tail and the ratio of tails is the value. No fixed cut-off per
// segment keeps that, so the window is relative to what each frame keeps. Segments are grouped by viseme (one pair of
// rates, one set of strongly-set curves) in centre order. For each frame and curve the largest term among each group's
// nearest segment either side is a lower bound on the kept sum, and a group is walked outward only while its largest
// possible dominance at that distance can still reach SpeechEpsilon / N of that bound: what is left out is then under
// SpeechEpsilon of what is kept.

#include "Facial/McpFacialActing.h"

namespace McpFacial
{
namespace
{
/** A segment either side of a frame: the exponent's argument X (its rate times its distance to the k) and its falloff
 *  exp(-X), the same for every curve, since only the dominance's scale depends on the curve. */
struct FFaTerm
{
	int32 Segment = 0;
	double X = 0.0;
	double Falloff = 0.0;
};

/** One viseme's segments in centre order, and those walked from the frame so far on either side, nearest first. */
struct FFaGroup
{
	TArray<int32> Members;
	double TopBoost = 0.0;
	int32 Next = 0;  // the first member whose centre is after the frame
	TArray<FFaTerm> Walked[2];  // 0: before the frame (carried over), 1: after it (anticipated)
};

double FaCentre(const FSegment& S)
{
	return 0.5 * (S.Start + S.End);
}
} // namespace

FString TakeRefusal(double Seconds)
{
	// Asked as "within", so a time that is no number is refused too.
	if (Seconds <= MaxActingSeconds) return FString();
	return FString::Printf(TEXT("The take would run to %.1f s, past the %.0f s (ten minutes) one bake makes: bake a longer line in parts."), FMath::Min(Seconds, 1e12), MaxActingSeconds);
}

void SolveSpeech(const TArray<FSegment>& Segments, const TArray<int32>& Viseme, const TArray<FViseme>& Visemes, const TArray<FString>& Curves, int32 Speech, int32 Frames, const TArray<double>& Boost,
	const FActing& O, TArray<TArray<float>>& F, TArray<TArray<float>>& G)
{
	const int32 NS = Segments.Num(), NV = Visemes.Num();
	const double Lambda = FMath::Loge(double(FMath::Max(1, NS)) / SpeechEpsilon);
	TArray<FFaGroup> Groups;
	Groups.SetNum(NV);
	for (int32 S = 0; S < NS; ++S) Groups[Viseme[S]].Members.Add(S);
	for (FFaGroup& Group : Groups)
	{
		Group.Members.StableSort([&](int32 A, int32 B) { return FaCentre(Segments[A]) < FaCentre(Segments[B]); });
		for (const int32 S : Group.Members) Group.TopBoost = FMath::Max(Group.TopBoost, Boost[S]);
	}
	// The logs of the dominances the bound compares, once: each segment's strong one, each group's largest strong one, the
	// weak one. A dominance of 0 adds nothing to any sum and is left out of the bound.
	const double NoAmp = -TNumericLimits<double>::Max();
	auto LogOf = [NoAmp](double Amp) { return Amp > 0.0 ? FMath::Loge(Amp) : NoAmp; };
	const double LogWeak = LogOf(O.Weak);
	TArray<double> LogStrong, LogTop;
	for (int32 S = 0; S < NS; ++S) LogStrong.Add(LogOf(Visemes[Viseme[S]].Alpha * Boost[S]));
	for (int32 V = 0; V < NV; ++V) LogTop.Add(LogOf(Visemes[V].Alpha * Groups[V].TopBoost));
	// Per curve and viseme, the target it sets (null: it leaves the curve free, weakly).
	TArray<const float*> TargetOf;
	TargetOf.SetNum(Speech * NV);
	for (int32 P = 0; P < Speech; ++P)
		for (int32 V = 0; V < NV; ++V) TargetOf[P * NV + V] = Visemes[V].Target.Find(Curves[P]);
	F.Init(TArray<float>(), Speech);
	G.Init(TArray<float>(), Speech);
	for (int32 P = 0; P < Speech; ++P)
	{
		F[P].SetNumZeroed(Frames);
		G[P].SetNumZeroed(Frames);
	}
	for (int32 Fr = 0; Fr < Frames; ++Fr)
	{
		const double T = Fr / O.FrameRate;
		// Walks side Side of group V outward until its last term's X passes Limit (none past it can come back under).
		auto Extend = [&](int32 V, int32 Side, double Limit)
		{
			FFaGroup& Group = Groups[V];
			TArray<FFaTerm>& Walked = Group.Walked[Side];
			while (Walked.IsEmpty() || Walked.Last().X <= Limit)
			{
				const int32 I = Side == 0 ? Group.Next - 1 - Walked.Num() : Group.Next + Walked.Num();
				if (I < 0 || I >= Group.Members.Num()) return;
				const int32 S = Group.Members[I];
				const double Tau = T - FaCentre(Segments[S]);
				const double X = (Tau < 0.0 ? Visemes[V].Anticipation : Visemes[V].Carryover) * FMath::Pow(FMath::Abs(Tau), O.Exponent);
				Walked.Add({S, X, FMath::Exp(-X)});
			}
		};
		for (int32 V = 0; V < NV; ++V)
		{
			FFaGroup& Group = Groups[V];
			while (Group.Next < Group.Members.Num() && FaCentre(Segments[Group.Members[Group.Next]]) <= T) ++Group.Next;
			for (int32 Side = 0; Side < 2; ++Side)
			{
				Group.Walked[Side].Reset();
				Extend(V, Side, -1.0);  // the nearest member alone
			}
		}
		for (int32 P = 0; P < Speech; ++P)
		{
			// The bound: the largest term (as its log, which a long pause cannot underflow) among the nearest members.
			double Floor = NoAmp;
			for (int32 V = 0; V < NV; ++V)
				for (const TArray<FFaTerm>& Walked : Groups[V].Walked)
				{
					const double LogAmp = Walked.IsEmpty() ? NoAmp : TargetOf[P * NV + V] ? LogStrong[Walked[0].Segment] : LogWeak;
					if (LogAmp != NoAmp) Floor = FMath::Max(Floor, LogAmp - Walked[0].X);
				}
			double Num = 0.0, Den = 0.0, Strong = 0.0;
			for (int32 V = 0; V < NV; ++V)
			{
				const float* Target = TargetOf[P * NV + V];
				const double Top = Target ? LogTop[V] : LogWeak;
				if (Groups[V].Members.IsEmpty() || Top == NoAmp) continue;
				// A member past this X is under exp(Top - X) < exp(Floor - Lambda), SpeechEpsilon / N of the bound.
				const double Limit = Top - Floor + Lambda;
				for (int32 Side = 0; Side < 2; ++Side)
				{
					Extend(V, Side, Limit);
					for (const FFaTerm& Term : Groups[V].Walked[Side])
					{
						if (Term.X > Limit) break;
						// The term exactly as the sum over every segment forms it.
						const double D = (Target ? Visemes[V].Alpha * Boost[Term.Segment] : O.Weak) * Term.Falloff;
						Num += D * (Target ? *Target : 0.0);
						Den += D;
						if (Target) Strong += D;
					}
				}
			}
			F[P][Fr] = Den > 0.0 ? float(Num / Den) : 0.f;
			G[P][Fr] = Den > 0.0 ? float(Strong / Den) : 0.f;
		}
	}
}
} // namespace McpFacial
