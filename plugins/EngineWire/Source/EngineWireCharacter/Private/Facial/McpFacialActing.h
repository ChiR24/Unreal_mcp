// Copyright (c) 2025 EngineWire Contributors
#pragma once

// Facial acting: a performance built from layers and baked into a take.
// - Speech by Cohen and Massaro's (1993) co-articulation model: each phonetic segment s has, for each curve p it sets,
//   a target T_sp and a dominance D_sp(t) = a_sp exp(-theta |t - c_s|^k) around its centre c_s, theta the anticipatory
//   rate before the centre and the carry-over rate after it; a curve is the dominance-weighted mean of the segments'
//   targets, F_p(t) = sum_s D_sp T_sp / sum_s D_sp. A segment sets the curves its viseme needs strongly (a high a) and
//   the rest weakly, so a curve it leaves free takes its neighbours' shape: the lips of /s/ already round for the /u/
//   after it. Bilabials must close whatever the rate of speech: a /p b m/ that does not reach closure has its dominance
//   doubled until it does (at most six times), the hard constraint the model leaves out. Each frame sums only the
//   segments near enough to matter (SolveSpeech), within SpeechEpsilon of the sum over every segment.
// - Expression layers (named curve values held over a span, eased in and out) summed beneath the speech: a curve the
//   current segment sets strongly is the speech's alone, a free one adds the layers to it, F + (1 - g_p) E_p with g_p
//   the strong share of p's dominance.
// - Blinks at the spontaneous rate of conversation (about 17 a minute, Bentivoglio et al. 1997), seeded.

#include "Facial/McpFacial.h"

namespace McpFacial
{
/** One phonetic segment: its phoneme (ARPAbet, stress digits ignored) or viseme, and its span in seconds. */
struct FSegment
{
	FString Phoneme;
	double Start = 0.0;
	double End = 0.0;
};

/** A viseme: the curves it sets strongly (Target) and its dominance. */
struct FViseme
{
	FString Name;
	TMap<FString, float> Target;
	double Alpha = 1.0;
	double Anticipation = 20.0;  // 1/s
	double Carryover = 15.0;     // 1/s
};

/** The 15 visemes of the common phoneme-to-viseme set (sil PP FF TH DD kk CH SS nn RR aa E ih oh ou) on ARKit names. */
TArray<FViseme> DefaultVisemes();
/** The viseme of an ARPAbet phoneme (or a viseme's own name), INDEX_NONE when it is neither. */
int32 VisemeOf(const TArray<FViseme>& Visemes, const FString& Phoneme);

/** The longest take baked (ten minutes: 144,000 frames at the highest rate) and the most segments, layers and layer
 *  curve values one bake takes. The solve, the closure check and the measures scale with these, so a call past them is
 *  refused rather than left to run for hours. */
constexpr double MaxActingSeconds = 600.0;
constexpr double MaxActingFrameRate = 240.0;
constexpr int32 MaxActingSegments = 20000;
constexpr int32 MaxActingLayers = 64;
constexpr int32 MaxActingLayerCurves = 256;
/** What a frame's speech sum may leave out, as a share of what it keeps. */
constexpr double SpeechEpsilon = 1e-7;

/** Why a take ending at Seconds is not baked (past MaxActingSeconds, or no finite time); empty when it is baked. */
FString TakeRefusal(double Seconds);

/** How a time becomes a frame. */
enum class EFrameRound : uint8
{
	Down,
	Up,
	Nearest
};

/** The frame at Time, held to [Lo, Hi] while still a double: a time far outside the take (or no number) is a bound, not
 *  an integer overflow. */
inline int32 FrameAt(double Time, double FrameRate, EFrameRound Round, int32 Lo, int32 Hi)
{
	const double X = Time * FrameRate;
	if (!(X > double(Lo))) return Lo;
	if (X >= double(Hi)) return Hi;
	return Round == EFrameRound::Down ? FMath::FloorToInt(X) : Round == EFrameRound::Up ? FMath::CeilToInt(X) : FMath::RoundToInt(X);
}

struct FActing
{
	double FrameRate = 30.0;
	double Weak = 0.05;          // the dominance a segment keeps on the curves it leaves free (target 0)
	double Exponent = 1.0;       // k
	double CloseShare = 0.75;    // a bilabial closes when mouthClose reaches this share of its target
	bool bEnforceClosure = true;
	int32 BlinksPerMinute = 17;  // 0: none
	double BlinkSeconds = 0.2;
	int32 Seed = 1;
};

struct FLayer
{
	TMap<FString, float> Curves;
	double Start = 0.0, End = 0.0, BlendIn = 0.2, BlendOut = 0.3, Weight = 1.0;
};

/** What the bake measured. */
struct FActingReport
{
	int32 Bilabials = 0, Closed = 0, Boosted = 0;
	int32 Rounded = 0;           // rounded vowels with a free-lipped segment before them
	double Anticipation = 0.0;   // mean pucker at that segment's centre over the vowel's peak
	int32 Targets = 0, Reached = 0;
	int32 Blinks = 0;
};

/** The report's measures of a baked take: targets reached at each segment's centre, and the share of a rounded vowel's
 *  rounding the free-lipped segment before it already has. */
void MeasureActing(const TArray<FSegment>& Segments, const TArray<int32>& Viseme, const TArray<FViseme>& Visemes, const FTake& Take, FActingReport& Report);
/** The speech curves (the first Speech of Curves) over Frames at Options.FrameRate: per curve and frame the
 *  dominance-weighted target F and the strong share G, each segment's dominance scaled by its Boost. A frame leaves a
 *  segment out only when its term is under SpeechEpsilon / (the number of segments) of a term the frame keeps, so all it
 *  leaves out is under SpeechEpsilon of what it keeps, and F and G (weighted means of targets in [0, 1]) are within
 *  SpeechEpsilon of the sum over every segment. */
void SolveSpeech(const TArray<FSegment>& Segments, const TArray<int32>& Viseme, const TArray<FViseme>& Visemes, const TArray<FString>& Curves, int32 Speech, int32 Frames, const TArray<double>& Boost,
	const FActing& Options, TArray<TArray<float>>& F, TArray<TArray<float>>& G);
/** Speech, layers and blinks baked into a take of Seconds at Options.FrameRate. Segments index Visemes by Viseme. */
FTake BakeActing(const TArray<FSegment>& Segments, const TArray<int32>& Viseme, const TArray<FViseme>& Visemes, const TArray<FLayer>& Layers, double Seconds, const FActing& Options, FActingReport& Report);

bool HandleBakeFacialLayers(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpFacial
