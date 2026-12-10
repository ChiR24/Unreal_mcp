// Copyright (c) 2025 EngineWire Contributors

#include "Facial/McpFacialActing.h"

#include "Math/RandomStream.h"

namespace McpFacial
{
namespace
{
FViseme Make(const TCHAR* Name, std::initializer_list<TPair<const TCHAR*, float>> Target, double Alpha = 1.0, double Rate = 20.0)
{
	FViseme V;
	V.Name = Name;
	for (const TPair<const TCHAR*, float>& T : Target) V.Target.Add(T.Key, T.Value);
	V.Alpha = Alpha;
	V.Anticipation = Rate;
	V.Carryover = 0.75 * Rate;
	return V;
}

double Ramp(double X)
{
	X = FMath::Clamp(X, 0.0, 1.0);
	return X * X * (3.0 - 2.0 * X);
}
} // namespace

TArray<FViseme> DefaultVisemes()
{
	// The lips and jaw each viseme sets; bilabials and labiodentals set theirs sharply and strongly.
	return {
		Make(TEXT("sil"), {{TEXT("jawOpen"), 0.f}, {TEXT("mouthFunnel"), 0.f}, {TEXT("mouthPucker"), 0.f}, {TEXT("mouthClose"), 0.f}}, 0.5, 12.0),
		Make(TEXT("PP"), {{TEXT("jawOpen"), 0.05f}, {TEXT("mouthClose"), 0.35f}, {TEXT("mouthPressLeft"), 0.5f}, {TEXT("mouthPressRight"), 0.5f}}, 1.5, 40.0),
		Make(TEXT("FF"), {{TEXT("jawOpen"), 0.1f}, {TEXT("mouthRollLower"), 0.6f}, {TEXT("mouthUpperUpLeft"), 0.25f}, {TEXT("mouthUpperUpRight"), 0.25f}}, 1.2, 35.0),
		Make(TEXT("TH"), {{TEXT("jawOpen"), 0.15f}, {TEXT("tongueOut"), 0.4f}}),
		Make(TEXT("DD"), {{TEXT("jawOpen"), 0.2f}}, 0.8),
		Make(TEXT("kk"), {{TEXT("jawOpen"), 0.25f}}, 0.7),
		Make(TEXT("CH"), {{TEXT("jawOpen"), 0.15f}, {TEXT("mouthFunnel"), 0.5f}, {TEXT("mouthPucker"), 0.3f}}),
		Make(TEXT("SS"), {{TEXT("jawOpen"), 0.08f}, {TEXT("mouthStretchLeft"), 0.35f}, {TEXT("mouthStretchRight"), 0.35f}}, 0.9),
		Make(TEXT("nn"), {{TEXT("jawOpen"), 0.15f}}, 0.7),
		Make(TEXT("RR"), {{TEXT("jawOpen"), 0.15f}, {TEXT("mouthFunnel"), 0.3f}, {TEXT("mouthPucker"), 0.35f}}),
		Make(TEXT("aa"), {{TEXT("jawOpen"), 0.6f}, {TEXT("mouthLowerDownLeft"), 0.3f}, {TEXT("mouthLowerDownRight"), 0.3f}, {TEXT("mouthPucker"), 0.f}}, 1.0, 15.0),
		Make(TEXT("E"), {{TEXT("jawOpen"), 0.35f}, {TEXT("mouthStretchLeft"), 0.4f}, {TEXT("mouthStretchRight"), 0.4f}, {TEXT("mouthPucker"), 0.f}}, 1.0, 15.0),
		Make(TEXT("ih"), {{TEXT("jawOpen"), 0.2f}, {TEXT("mouthStretchLeft"), 0.5f}, {TEXT("mouthStretchRight"), 0.5f}, {TEXT("mouthPucker"), 0.f}}, 1.0, 15.0),
		Make(TEXT("oh"), {{TEXT("jawOpen"), 0.4f}, {TEXT("mouthFunnel"), 0.6f}, {TEXT("mouthPucker"), 0.3f}}, 1.0, 15.0),
		Make(TEXT("ou"), {{TEXT("jawOpen"), 0.15f}, {TEXT("mouthPucker"), 0.85f}, {TEXT("mouthFunnel"), 0.4f}}, 1.0, 15.0),
	};
}

int32 VisemeOf(const TArray<FViseme>& Visemes, const FString& Phoneme)
{
	for (int32 I = 0; I < Visemes.Num(); ++I)
	{
		if (Visemes[I].Name.Equals(Phoneme, ESearchCase::CaseSensitive)) return I;
	}
	FString P = Phoneme.ToUpper();
	while (P.Len() && FChar::IsDigit(P[P.Len() - 1])) P.LeftChopInline(1);
	static const TMap<FString, FString> Arpabet = {
		{TEXT("P"), TEXT("PP")}, {TEXT("B"), TEXT("PP")}, {TEXT("M"), TEXT("PP")}, {TEXT("F"), TEXT("FF")}, {TEXT("V"), TEXT("FF")},
		{TEXT("TH"), TEXT("TH")}, {TEXT("DH"), TEXT("TH")}, {TEXT("T"), TEXT("DD")}, {TEXT("D"), TEXT("DD")}, {TEXT("K"), TEXT("kk")},
		{TEXT("G"), TEXT("kk")}, {TEXT("NG"), TEXT("kk")}, {TEXT("HH"), TEXT("kk")}, {TEXT("CH"), TEXT("CH")}, {TEXT("JH"), TEXT("CH")},
		{TEXT("SH"), TEXT("CH")}, {TEXT("ZH"), TEXT("CH")}, {TEXT("S"), TEXT("SS")}, {TEXT("Z"), TEXT("SS")}, {TEXT("N"), TEXT("nn")},
		{TEXT("L"), TEXT("nn")}, {TEXT("R"), TEXT("RR")}, {TEXT("ER"), TEXT("RR")}, {TEXT("AA"), TEXT("aa")}, {TEXT("AE"), TEXT("aa")},
		{TEXT("AH"), TEXT("aa")}, {TEXT("AW"), TEXT("aa")}, {TEXT("AY"), TEXT("aa")}, {TEXT("EH"), TEXT("E")}, {TEXT("EY"), TEXT("E")},
		{TEXT("IH"), TEXT("ih")}, {TEXT("IY"), TEXT("ih")}, {TEXT("Y"), TEXT("ih")}, {TEXT("AO"), TEXT("oh")}, {TEXT("OW"), TEXT("oh")},
		{TEXT("OY"), TEXT("oh")}, {TEXT("UH"), TEXT("ou")}, {TEXT("UW"), TEXT("ou")}, {TEXT("W"), TEXT("ou")}, {TEXT("SIL"), TEXT("sil")},
		{TEXT("SP"), TEXT("sil")}, {TEXT(""), TEXT("sil")}};
	const FString* Name = Arpabet.Find(P);
	return Name ? VisemeOf(Visemes, *Name) : INDEX_NONE;
}

FTake BakeActing(const TArray<FSegment>& Segments, const TArray<int32>& Viseme, const TArray<FViseme>& Visemes, const TArray<FLayer>& Layers, double Seconds, const FActing& O, FActingReport& Report)
{
	FTake Take;
	Take.FrameRate = O.FrameRate;
	Take.Frames = FMath::Max(2, FMath::CeilToInt(Seconds * O.FrameRate) + 1);
	TArray<FString> Curves;
	for (const FViseme& V : Visemes) for (const TPair<FString, float>& T : V.Target) Curves.AddUnique(T.Key);
	const int32 Speech = Curves.Num();
	for (const FLayer& L : Layers) for (const TPair<FString, float>& C : L.Curves) Curves.AddUnique(C.Key);
	if (O.BlinksPerMinute > 0) { Curves.AddUnique(TEXT("eyeBlinkLeft")); Curves.AddUnique(TEXT("eyeBlinkRight")); }
	const int32 NS = Segments.Num(), NF = Take.Frames;
	TArray<double> Boost;
	Boost.Init(1.0, NS);
	TArray<TArray<float>> F, G;  // speech value and strong share, per curve, per frame
	const int32 Close = Curves.IndexOfByKey(FString(TEXT("mouthClose"))), Jaw = Curves.IndexOfByKey(FString(TEXT("jawOpen")));
	for (int32 Round = 0; Round < 7; ++Round)
	{
		F.Init(TArray<float>(), Speech);
		G.Init(TArray<float>(), Speech);
		for (int32 P = 0; P < Speech; ++P)
		{
			F[P].SetNumZeroed(NF);
			G[P].SetNumZeroed(NF);
			for (int32 Fr = 0; Fr < NF; ++Fr)
			{
				const double T = Fr / O.FrameRate;
				double Num = 0.0, Den = 0.0, Strong = 0.0;
				for (int32 S = 0; S < NS; ++S)
				{
					const FViseme& V = Visemes[Viseme[S]];
					const float* Target = V.Target.Find(Curves[P]);
					const double Tau = T - 0.5 * (Segments[S].Start + Segments[S].End);
					const double D = (Target ? V.Alpha * Boost[S] : O.Weak) * FMath::Exp(-(Tau < 0.0 ? V.Anticipation : V.Carryover) * FMath::Pow(FMath::Abs(Tau), O.Exponent));
					Num += D * (Target ? *Target : 0.0);
					Den += D;
					if (Target) Strong += D;
				}
				F[P][Fr] = Den > 0.0 ? float(Num / Den) : 0.f;
				G[P][Fr] = Den > 0.0 ? float(Strong / Den) : 0.f;
			}
		}
		// Bilabials that do not close get their dominance doubled, and the speech is solved again.
		Report.Bilabials = Report.Closed = 0;
		bool bAgain = false;
		for (int32 S = 0; S < NS; ++S)
		{
			const float* Target = Visemes[Viseme[S]].Target.Find(TEXT("mouthClose"));
			if (!Target || *Target <= 0.f || Close == INDEX_NONE || Close >= Speech) continue;
			++Report.Bilabials;
			// The lips meet when they press together and the jaw is up: mouthClose at its share of the target with the
			// jaw within 0.1 of the bilabial's own, on some frame of the segment.
			const float* JawTarget = Visemes[Viseme[S]].Target.Find(TEXT("jawOpen"));
			bool bMet = false;
			const int32 A = FMath::Clamp(FMath::FloorToInt(Segments[S].Start * O.FrameRate), 0, NF - 1), B = FMath::Clamp(FMath::CeilToInt(Segments[S].End * O.FrameRate), 0, NF - 1);
			for (int32 Fr = A; Fr <= B; ++Fr) bMet |= F[Close][Fr] >= O.CloseShare * *Target && (Jaw == INDEX_NONE || !JawTarget || F[Jaw][Fr] <= *JawTarget + 0.1f);
			if (bMet) { ++Report.Closed; continue; }
			if (O.bEnforceClosure && Round < 6) { Boost[S] *= 2.0; ++Report.Boosted; bAgain = true; }
		}
		if (!bAgain) break;
	}
	// The layers beneath, the blinks over them.
	TArray<float> Blink;
	Blink.SetNumZeroed(NF);
	if (O.BlinksPerMinute > 0)
	{
		FRandomStream Random(O.Seed);
		const double Mean = 60.0 / O.BlinksPerMinute;
		for (double T = 0.5 + Random.FRand() * Mean; T + O.BlinkSeconds < Seconds; T += FMath::Max(1.2, -Mean * FMath::Loge(FMath::Max(1e-6, double(Random.FRand())))))
		{
			++Report.Blinks;
			for (int32 Fr = 0; Fr < NF; ++Fr)
			{
				const double X = (Fr / O.FrameRate - T) / O.BlinkSeconds;
				if (X < 0.0 || X > 1.0) continue;
				Blink[Fr] = FMath::Max(Blink[Fr], float(X < 0.35 ? Ramp(X / 0.35) : 1.0 - Ramp((X - 0.35) / 0.65)));
			}
		}
	}
	for (int32 P = 0; P < Curves.Num(); ++P)
	{
		FTrack& Track = Take.Tracks.AddDefaulted_GetRef();
		Track.Name = Curves[P];
		Track.Values.SetNumZeroed(NF);
		for (int32 Fr = 0; Fr < NF; ++Fr)
		{
			const double T = Fr / O.FrameRate;
			double E = 0.0;
			for (const FLayer& L : Layers)
			{
				const float* V = L.Curves.Find(Curves[P]);
				if (!V || T < L.Start || T > L.End) continue;
				E += L.Weight * *V * Ramp(L.BlendIn > 0.0 ? (T - L.Start) / L.BlendIn : 1.0) * Ramp(L.BlendOut > 0.0 ? (L.End - T) / L.BlendOut : 1.0);
			}
			double V = P < Speech ? F[P][Fr] + (1.0 - G[P][Fr]) * E : E;
			if (Curves[P].StartsWith(TEXT("eyeBlink"))) V = FMath::Max(V, double(Blink[Fr]));
			Track.Values[Fr] = float(FMath::Clamp(V, 0.0, 1.0));
		}
	}
	// A viseme curve no segment of this line ever moves is left out of the take.
	Take.Tracks.RemoveAll([](const FTrack& T) { return !T.Values.ContainsByPredicate([](float V) { return V != 0.f; }); });
	MeasureActing(Segments, Viseme, Visemes, Take, Report);
	return Take;
}
} // namespace McpFacial
