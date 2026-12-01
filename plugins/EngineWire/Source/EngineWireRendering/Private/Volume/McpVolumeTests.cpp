// Copyright (c) 2025 EngineWire Contributors

#include "Volume/McpVolume.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVolumeTest, "EngineWire.Rendering.SparseVolume", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// Twelve frames of a column growing steadily from 20 to 64 voxels tall, 16-bit, at the origin.
McpVolume::FSequence SvGrowing()
{
	McpVolume::FSequence Out;
	Out.Resolution = FIntVector(32, 32, 64);
	Out.Mips = 3;
	Out.FormatA = TEXT("PF_R16F");
	Out.BytesPerVoxel = 2;
	for (int32 Frame = 0; Frame < 12; ++Frame)
	{
		McpVolume::FFrame& Row = Out.Frames.AddDefaulted_GetRef();
		Row.Max = FIntVector(32, 32, 20 + 4 * Frame);
		Row.Pages = 4 * (2 + Frame / 3);
		Row.AllPages = Row.Pages + 2;
		Row.Bytes = Row.AllPages * 5832.0 * 2;
	}
	return Out;
}

TMap<FString, int32> SvChecks(const TSharedPtr<FJsonObject>& Verified, const TCHAR* Field)
{
	TMap<FString, int32> Out;
	for (const TSharedPtr<FJsonValue>& Row : Verified->GetArrayField(Field))
	{
		Out.Add(Row->AsObject()->GetStringField(TEXT("check")), static_cast<int32>(Row->AsObject()->GetNumberField(TEXT("count"))));
	}
	return Out;
}

McpVolume::FPlayer SvPlayer()
{
	McpVolume::FPlayer Out;
	Out.Actor = TEXT("Smoke");
	Out.bVolumeMaterial = true;
	Out.MaterialVolume = TEXT("/Game/V.V");
	Out.Resolution = FIntVector(32, 32, 64);
	Out.EndFrame = 11;
	Out.FrameRate = 24;
	Out.bPlaying = true;
	return Out;
}
} // namespace

bool FMcpVolumeTest::RunTest(const FString& Parameters)
{
	const McpVolume::FLimits Limits;
	McpVolume::FSequence Sequence = SvGrowing();
	TestEqual(TEXT("a steady sequence passes"), McpVolume::Verify(Sequence, nullptr, FString(), Limits)->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	const McpVolume::FPlayer Player = SvPlayer();
	const TSharedPtr<FJsonObject> Played = McpVolume::Verify(Sequence, &Player, TEXT("/Game/V.V"), Limits);
	TestEqual(TEXT("and so does its player"), Played->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	TestEqual(TEXT("with no notes"), Played->GetArrayField(TEXT("notes")).Num(), 0);

	McpVolume::FSequence Faulty = SvGrowing();
	Faulty.Frames[5].Pages = 2;
	Faulty.Frames[8].Pages = 0;
	Faulty.Frames[10].Max.Z = 30;
	Faulty.FormatA = TEXT("PF_R32_FLOAT");
	Faulty.bFullPrecision = true;
	for (McpVolume::FFrame& Frame : Faulty.Frames)
	{
		Frame.Min.X = 4;
	}
	const TSharedPtr<FJsonObject> Bad = McpVolume::Verify(Faulty, nullptr, FString(), Limits);
	const TMap<FString, int32> Problems = SvChecks(Bad, TEXT("problems")), Notes = SvChecks(Bad, TEXT("notes"));
	TestEqual(TEXT("the dropped frame"), Problems.FindRef(TEXT("dropped_frames")), 1);
	TestEqual(TEXT("the empty frame"), Problems.FindRef(TEXT("empty_frames")), 1);
	TestTrue(TEXT("the bounds that pop"), Notes.FindRef(TEXT("popping_bounds")) >= 1);
	TestEqual(TEXT("32-bit voxels"), Notes.FindRef(TEXT("full_precision")), 1);
	TestEqual(TEXT("bounds off the origin"), Notes.FindRef(TEXT("offset_bounds")), 1);

	McpVolume::FLimits Tight;
	Tight.BudgetMb = 0.5;
	TestEqual(TEXT("a pool over budget"), SvChecks(McpVolume::Verify(Sequence, nullptr, FString(), Tight), TEXT("problems")).FindRef(TEXT("over_budget")), 1);

	McpVolume::FPlayer Wrong = SvPlayer();
	Wrong.MaterialVolume = TEXT("/Game/Other.Other");
	Wrong.Resolution = FIntVector(128);
	Wrong.EndFrame = 40;
	Wrong.FrameRate = 0;
	Wrong.StepFactor = 4;
	Wrong.Scale = FVector(1, 1, 5);
	const TSharedPtr<FJsonObject> Misplayed = McpVolume::Verify(Sequence, &Wrong, TEXT("/Game/V.V"), Limits);
	const TMap<FString, int32> Played2 = SvChecks(Misplayed, TEXT("problems")), PlayNotes = SvChecks(Misplayed, TEXT("notes"));
	for (const TCHAR* Check : {TEXT("other_sparse_volume"), TEXT("resolution_mismatch"), TEXT("frame_range"), TEXT("frame_rate_zero")})
	{
		TestEqual(Check, Played2.FindRef(Check), 1);
	}
	TestEqual(TEXT("coarse steps"), PlayNotes.FindRef(TEXT("coarse_steps")), 1);
	TestEqual(TEXT("stretched voxels"), PlayNotes.FindRef(TEXT("stretched_voxels")), 1);
	McpVolume::FPlayer Plain = SvPlayer();
	Plain.bVolumeMaterial = false;
	Plain.MaterialVolume.Empty();
	TestEqual(TEXT("a surface material"), SvChecks(McpVolume::Verify(Sequence, &Plain, TEXT("/Game/V.V"), Limits), TEXT("problems")).FindRef(TEXT("material_not_volume")), 1);

	// The plume rises: its first frame is lower than its last, both sparse.
	const auto Top = [](const TArray<float>& Voxels, int32 Resolution, int32& Filled)
	{
		int32 High = -1;
		Filled = 0;
		for (int32 Index = 0; Index < Voxels.Num(); ++Index)
		{
			Filled += Voxels[Index] > 0.f ? 1 : 0;
			High = Voxels[Index] > 0.f ? FMath::Max(High, Index / (Resolution * Resolution)) : High;
		}
		return High;
	};
	int32 FirstFilled = 0, LastFilled = 0, CloudFilled = 0;
	const int32 FirstTop = Top(McpVolume::Density(McpVolume::EShape::Plume, 32, 0, 8, 7, 1.0), 32, FirstFilled);
	const int32 LastTop = Top(McpVolume::Density(McpVolume::EShape::Plume, 32, 7, 8, 7, 1.0), 32, LastFilled);
	TestTrue(TEXT("the plume rises"), FirstTop >= 0 && LastTop > FirstTop + 10);
	TestTrue(TEXT("and stays sparse"), LastFilled > 0 && LastFilled < 32 * 32 * 32 / 2);
	Top(McpVolume::Density(McpVolume::EShape::Cloud, 32, 0, 1, 7, 1.0), 32, CloudFilled);
	TestTrue(TEXT("the cloud holds voxels"), CloudFilled > 100 && CloudFilled < 32 * 32 * 32 / 2);
	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
