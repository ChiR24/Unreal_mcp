// Copyright (c) 2025 EngineWire Contributors

#include "Facial/McpFacial.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFacialTest, "EngineWire.Character.Facial", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// Syllables at 1.5 a second: the mouth opens and shuts, never below zero.
float FaSyllable(int32 Frame)
{
	const float Wave = FMath::Sin(2.f * PI * 1.5f * Frame / 30.f);
	return Wave > 0.f ? Wave * Wave : 0.f;
}

// Three seconds at 30 fps: a jaw on the syllables and a brow drifting slowly above zero.
McpFacial::FTake FaTake()
{
	McpFacial::FTake Take;
	Take.Frames = 90;
	McpFacial::FTrack Jaw{TEXT("jawOpen")}, Brow{TEXT("browInnerUp")};
	for (int32 Frame = 0; Frame < Take.Frames; ++Frame)
	{
		Jaw.Values.Add(FaSyllable(Frame));
		Brow.Values.Add(0.4f + 0.1f * FMath::Sin(2.f * PI * Frame / 90.f));
	}
	Take.Tracks = {Jaw, Brow};
	return Take;
}

TMap<FString, int32> FaCounts(const TSharedPtr<FJsonObject>& Verified, const TCHAR* Field)
{
	TMap<FString, int32> Out;
	for (const TSharedPtr<FJsonValue>& Row : Verified->GetArrayField(Field))
	{
		Out.Add(Row->AsObject()->GetStringField(TEXT("check")), static_cast<int32>(Row->AsObject()->GetNumberField(TEXT("count"))));
	}
	return Out;
}
} // namespace

bool FMcpFacialTest::RunTest(const FString& Parameters)
{
	const McpFacial::FLimits Limits;
	const McpFacial::FTake Clean = FaTake();
	TestEqual(TEXT("a clean take passes"), McpFacial::Verify(Clean, nullptr, nullptr, Limits)->GetStringField(TEXT("verdict")), FString(TEXT("ok")));

	// A capture's faults: a spike on the jaw at rest, five frames where the solver lost the face, an overdriven brow.
	McpFacial::FTake Captured = FaTake();
	Captured.Tracks[0].Values[30] = 0.6f;
	for (int32 Frame = 50; Frame <= 54; ++Frame)
	{
		Captured.Tracks[0].Values[Frame] = Captured.Tracks[1].Values[Frame] = 0.f;
	}
	Captured.Tracks[1].Values[80] = 1.4f;
	const TMap<FString, int32> Faults = FaCounts(McpFacial::Verify(Captured, nullptr, nullptr, Limits), TEXT("problems"));
	TestEqual(TEXT("spikes"), Faults.FindRef(TEXT("spikes")), 2);  // the jaw's and the overdriven brow frame
	TestEqual(TEXT("dropouts"), Faults.FindRef(TEXT("dropouts")), 1);
	TestEqual(TEXT("out_of_range"), Faults.FindRef(TEXT("out_of_range")), 1);
	const TArray<TPair<int32, int32>> Lost = McpFacial::Dropouts(Captured, Limits);
	TestTrue(TEXT("the dropout spans frames 50-54"), Lost.Num() == 1 && Lost[0].Key == 50 && Lost[0].Value == 54);
	const TSharedPtr<FJsonObject> Fixed = McpFacial::Clean(Captured, McpFacial::FCleaning(), Limits);
	TestEqual(TEXT("five frames bridged"), static_cast<int32>(Fixed->GetNumberField(TEXT("dropoutFrames"))), 5);
	TestEqual(TEXT("the cleaned take passes"), McpFacial::Verify(Captured, nullptr, nullptr, Limits)->GetStringField(TEXT("verdict")), FString(TEXT("ok")));

	// Noise reads as jitter; a frozen curve as dead; a rig without a curve's name as unmapped.
	McpFacial::FTake Noisy = FaTake();
	FRandomStream Random(3);
	for (float& Value : Noisy.Tracks[1].Values)
	{
		Value = 0.4f + Random.FRandRange(-0.05f, 0.05f);
	}
	Noisy.Tracks.Add({TEXT("cheekPuff"), TArray<float>()});
	Noisy.Tracks.Last().Values.Init(0.f, Noisy.Frames);
	const TSet<FString> Rig{TEXT("jawOpen"), TEXT("browInnerUp")};
	const TSharedPtr<FJsonObject> Heard = McpFacial::Verify(Noisy, nullptr, &Rig, Limits);
	TestEqual(TEXT("jittery_curves"), FaCounts(Heard, TEXT("notes")).FindRef(TEXT("jittery_curves")), 1);
	TestEqual(TEXT("dead_curves"), FaCounts(Heard, TEXT("notes")).FindRef(TEXT("dead_curves")), 1);
	TestEqual(TEXT("unmapped_curves"), FaCounts(Heard, TEXT("problems")).FindRef(TEXT("unmapped_curves")), 1);
	McpFacial::Clean(Noisy, McpFacial::FCleaning(), Limits);
	TestEqual(TEXT("smoothing stills the jitter"), FaCounts(McpFacial::Verify(Noisy, nullptr, nullptr, Limits), TEXT("notes")).FindRef(TEXT("jittery_curves")), 0);

	// A voice whose syllables come six frames (200 ms) before the jaw's.
	McpFacial::FVoice Voice;
	for (int32 Frame = 0; Frame < Clean.Frames; ++Frame)
	{
		Voice.Loudness.Add(FaSyllable(Frame + 6));
		Voice.Crossings.Add(0.5f);
	}
	double Correlation = 0.0;
	TestEqual(TEXT("the jaw is six frames late"), McpFacial::Lag(Clean.Tracks[0].Values, Voice.Loudness, 15, Correlation), 6);
	TestTrue(TEXT("and follows the voice there"), Correlation > 0.95);
	TestEqual(TEXT("lipsync_offset"), FaCounts(McpFacial::Verify(Clean, &Voice, nullptr, Limits), TEXT("problems")).FindRef(TEXT("lipsync_offset")), 1);
	McpFacial::FTake Moved = Clean;
	McpFacial::FCleaning Shift;
	Shift.bSmooth = false;
	Shift.ShiftFrames = 6;
	McpFacial::Clean(Moved, Shift, Limits);
	TestEqual(TEXT("moved six frames earlier it is in sync"), McpFacial::Verify(Moved, &Voice, nullptr, Limits)->GetStringField(TEXT("verdict")), FString(TEXT("ok")));

	// Lip-sync made from the voice opens the jaw with it.
	const McpFacial::FTake Made = McpFacial::LipSync(Voice, 30.0, McpFacial::FLipSync());
	TestEqual(TEXT("a jaw and a funnel"), Made.Tracks.Num(), 2);
	TestTrue(TEXT("the made jaw is at most a frame behind"), FMath::Abs(McpFacial::Lag(Made.Tracks[0].Values, Voice.Loudness, 15, Correlation)) <= 1 && Correlation > 0.9);

	// Hearing: a 440 Hz tone at 16 kHz loud in its second half only.
	TArray<int16> Samples;
	for (int32 Sample = 0; Sample < 16000; ++Sample)
	{
		Samples.Add(static_cast<int16>((Sample < 8000 ? 1000.f : 20000.f) * FMath::Sin(2.f * PI * 440.f * Sample / 16000.f)));
	}
	const McpFacial::FVoice Tone = McpFacial::Listen(Samples, 1, 16000, 30.0, 31);
	TestTrue(TEXT("quiet then loud"), Tone.Loudness[5] < 0.1f && Tone.Loudness[25] > 0.95f);

	// Retargeting onto rig controls by name; an asked pair wins.
	const TArray<McpFacial::FMapping> Mapping = McpFacial::AutoMap({TEXT("jawOpen"), TEXT("eyeBlinkLeft"), TEXT("browInnerUp")},
		{TEXT("CTRL_expressions_jawOpen"), TEXT("CTRL_expressions_eyeBlinkLeft"), TEXT("CTRL_expressions_browRaiseIn")}, {{TEXT("browInnerUp"), TEXT("CTRL_expressions_browRaiseIn"), 0.5f}});
	TestEqual(TEXT("three mapped"), Mapping.Num(), 3);
	const McpFacial::FTake Retargeted = McpFacial::Retarget(Clean, Mapping);
	TestTrue(TEXT("renamed and scaled"), Retargeted.Tracks.Num() == 2 && Retargeted.Tracks[1].Name == TEXT("CTRL_expressions_browRaiseIn")
		&& FMath::IsNearlyEqual(Retargeted.Tracks[1].Values[0], 0.2f, 1e-4f));
	return true;
}
#endif
