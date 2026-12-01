// Copyright (c) 2025 EngineWire Contributors

#include "SimCache/McpSimCache.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_SIM_CACHE
#include "Chaos/ChaosCache.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSimCacheTest, "EngineWire.Physics.SimCache",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A cache of falling bodies at 30 frames a second for a second: particle p starts at x = 100 p, z = 500 and falls under
// gravity; Shift moves every key after ShiftAfter seconds by that much along y.
UChaosCache* Falling(int32 Particles, double ShiftCm = 0.0, double ShiftAfter = 0.0, int32 SkipFrame = INDEX_NONE)
{
	UChaosCache* Cache = NewObject<UChaosCache>(GetTransientPackage());
	for (int32 Particle = 0; Particle < Particles; ++Particle)
	{
		FPerParticleCacheData& Data = Cache->ParticleTracks.AddDefaulted_GetRef();
		Cache->TrackToParticle.Add(Particle);
		for (int32 Frame = 0; Frame <= 30; ++Frame)
		{
			if (Frame == SkipFrame || (SkipFrame != INDEX_NONE && Frame > SkipFrame && Frame < SkipFrame + 8))
			{
				continue;
			}
			const float Time = Frame / 30.0f;
			const float Shift = Time > ShiftAfter ? static_cast<float>(ShiftCm) : 0.0f;
			Data.TransformData.KeyTimestamps.Add(Time);
			Data.TransformData.RawTransformTrack.PosKeys.Add(FVector3f(100.0f * Particle, Shift, 500.0f - 490.0f * Time * Time));
			Data.TransformData.RawTransformTrack.RotKeys.Add(FQuat4f::Identity);
			Data.TransformData.RawTransformTrack.ScaleKeys.Add(FVector3f::OneVector);
		}
	}
	Cache->RecordedDuration = 1.0f;
	Cache->NumRecordedFrames = 31;
	return Cache;
}

FString Checks(const TSharedPtr<FJsonObject>& Verdict, const TCHAR* Field)
{
	FString Out;
	for (const TSharedPtr<FJsonValue>& Row : Verdict->GetArrayField(Field))
	{
		Out += Row->AsObject()->GetStringField(TEXT("check")) + TEXT(" ");
	}
	return Out.TrimEnd();
}
} // namespace

bool FMcpSimCacheTest::RunTest(const FString& Parameters)
{
	using namespace McpSimCache;
	const FCache Sound = Read(*Falling(3));
	TestEqual(TEXT("one series per particle"), Sound.Series.Num(), 3);
	TestEqual(TEXT("31 keys each"), Sound.Series[0].Times.Num(), 31);
	TestEqual(TEXT("frames a thirtieth of a second apart"), Sound.MedianStep, 1.0 / 30.0, 1.0e-4);
	TestEqual(TEXT("the fastest is the last frame's fall speed (980 cm/s at 1 s, less half a step)"), Sound.TopSpeed, 980.0 - 490.0 / 30.0, 1.0);
	TestEqual(TEXT("between keys a series is interpolated"), Sound.Series[1].At(0.5 + 1.0 / 60.0).Z, 500.0 - 0.5 * 490.0 * (FMath::Square(15.0 / 30.0) + FMath::Square(16.0 / 30.0)), 0.01);
	TestEqual(TEXT("a sound cache verifies"), Verify(TEXT("Test"), {Sound}, 10000.0)->GetStringField(TEXT("verdict")), FString(TEXT("ok")));

	// A body that comes to rest at frame 20: the engine's compression leaves the first and last key of the hold.
	UChaosCache* Resting = Falling(1);
	FParticleTransformTrack& Track = Resting->ParticleTracks[0].TransformData;
	Track.KeyTimestamps.RemoveAt(21, 9);
	Track.RawTransformTrack.PosKeys.RemoveAt(21, 9);
	Track.RawTransformTrack.RotKeys.RemoveAt(21, 9);
	Track.RawTransformTrack.ScaleKeys.RemoveAt(21, 9);
	Track.RawTransformTrack.PosKeys[21] = Track.RawTransformTrack.PosKeys[20];
	TestEqual(TEXT("a body at rest, its hold compressed, drops no frame"), Verify(TEXT("Test"), {Read(*Resting)}, 10000.0)->GetStringField(TEXT("verdict")), FString(TEXT("ok")));

	UChaosCache* Broken = Falling(2, 0.0, 0.0, 10);
	Broken->ParticleTracks[1].TransformData.RawTransformTrack.PosKeys[3].X = std::numeric_limits<float>::quiet_NaN();
	Broken->ParticleTracks[0].TransformData.RawTransformTrack.PosKeys[5].Z += 900.0f;
	const TSharedPtr<FJsonObject> Bad = Verify(TEXT("Test"), {Read(*Broken)}, 10000.0);
	TestEqual(TEXT("a broken cache has problems"), Bad->GetStringField(TEXT("verdict")), FString(TEXT("problems")));
	TestTrue(TEXT("the NaN is found"), Checks(Bad, TEXT("problems")).Contains(TEXT("non_finite")));
	TestTrue(TEXT("the eight missing frames are found"), Checks(Bad, TEXT("problems")).Contains(TEXT("dropped_frames")));
	TestTrue(TEXT("the 900 cm jump in a thirtieth of a second is an explosion"), Checks(Bad, TEXT("problems")).Contains(TEXT("explosion")));
	TestTrue(TEXT("an empty cache is empty"), Checks(Verify(TEXT("Test"), {Read(*NewObject<UChaosCache>(GetTransientPackage()))}, 10000.0), TEXT("problems")) == TEXT("empty"));

	const FDiff Same = Compare(Sound, Read(*Falling(3)), 1.0);
	TestEqual(TEXT("a cache matches its twin"), Same.MaxError, 0.0, 1.0e-6);
	TestEqual(TEXT("no particle over tolerance"), Same.OverTolerance, 0);
	TestTrue(TEXT("and none diverged"), Same.DivergedAt < 0.0);
	const FDiff Shifted = Compare(Sound, Read(*Falling(4, 2.0, 0.5)), 1.0);
	TestEqual(TEXT("a 2 cm shift is the largest gap"), Shifted.MaxError, 2.0, 1.0e-4);
	TestEqual(TEXT("it begins at the first key after half a second"), Shifted.DivergedAt, 16.0 / 30.0, 1.0e-4);
	TestEqual(TEXT("all three shared particles stray"), Shifted.OverTolerance, 3);
	TestEqual(TEXT("the fourth is extra"), Shifted.Extra.Num(), 1);
	TestEqual(TEXT("within a 3 cm tolerance nothing strays"), Compare(Sound, Read(*Falling(3, 2.0, 0.5)), 3.0).OverTolerance, 0);
	TestFalse(TEXT("two recordings of a second have no duration gap"), Same.bDurationGap);

	// A recording that stops at half a second: every key it has matches, but the half second it lacks is not a match.
	UChaosCache* Short = Falling(3);
	for (FPerParticleCacheData& Data : Short->ParticleTracks)
	{
		FParticleTransformTrack& Keys = Data.TransformData;
		Keys.KeyTimestamps.SetNum(16);
		Keys.RawTransformTrack.PosKeys.SetNum(16);
		Keys.RawTransformTrack.RotKeys.SetNum(16);
		Keys.RawTransformTrack.ScaleKeys.SetNum(16);
	}
	Short->RecordedDuration = 0.5f;
	Short->NumRecordedFrames = 16;
	const FDiff Cut = Compare(Sound, Read(*Short), 1.0);
	TestEqual(TEXT("the keys both have agree"), Cut.OverTolerance, 0);
	TestTrue(TEXT("but the half second missing is a duration gap"), Cut.bDurationGap);
	TestTrue(TEXT("in either order"), Compare(Read(*Short), Sound, 1.0).bDurationGap);
	FJsonObject Report;
	AddComparison(Report, {Sound}, {Read(*Short)}, 1.0);
	TestEqual(TEXT("so the comparison differs"), Report.GetStringField(TEXT("verdict")), FString(TEXT("differs")));
	// One frame short is within a step: the last key of a recording can land either side of its stop.
	UChaosCache* OneShort = Falling(3);
	OneShort->RecordedDuration = 1.0f - 1.0f / 30.0f;
	TestFalse(TEXT("a recording one frame step shorter has no gap"), Compare(Sound, Read(*OneShort), 1.0).bDurationGap);
	return true;
}
#endif
