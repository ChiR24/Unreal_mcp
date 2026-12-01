// Copyright (c) 2025 EngineWire Contributors
//
// verify_sparse_volume: the checks on a sparse volume texture and the Heterogeneous Volume playing it. A simulation
// export goes wrong in a few known ways: frames that came out empty or nearly so (a cache frame the solver dropped:
// the smoke blinks out for a frame), bounds that jump between frames (the volume pops), a streaming pool larger than
// the budget (the pool holds the largest frame times StreamingPoolSizeFactor, its tiles expanded on the GPU), 32-bit
// voxels where 16 do, and bounds that start away from the origin (memory spent on nothing). The player goes wrong by a
// material that is not a Volume material or samples another volume, a resolution or frame range out of step with the
// texture, no frame rate, coarse ray-march steps and non-uniform scale (stretched voxels).

#include "Volume/McpVolume.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpVolume
{
namespace
{
TArray<TSharedPtr<FJsonValue>> Triple(const FIntVector& Value)
{
	return {MakeShared<FJsonValueNumber>(Value.X), MakeShared<FJsonValueNumber>(Value.Y), MakeShared<FJsonValueNumber>(Value.Z)};
}

double Mb(double Bytes)
{
	return McpFindings::Round(Bytes / (1024.0 * 1024.0), 0.01);
}

void CheckPlayer(const FSequence& Sequence, const FPlayer& Player, const FString& Volume, const FLimits& Limits, TArray<TSharedPtr<FJsonValue>>& Problems,
	TArray<TSharedPtr<FJsonValue>>& Notes)
{
	using McpFindings::Finding;
	const int32 Frames = Sequence.Frames.Num();
	const bool bAnimated = Frames > 1;
	Finding(Problems, TEXT("renderer_off"), Player.bRendererOn ? 0 : 1, TEXT("r.HeterogeneousVolumes is 0: no Heterogeneous Volume renders."));
	Finding(Problems, TEXT("material_not_volume"), Player.bVolumeMaterial ? 0 : 1, FString::Printf(TEXT("%s has no material in the Volume domain: it draws nothing."), *Player.Actor));
	Finding(Problems, TEXT("no_sparse_volume"), Player.bVolumeMaterial && Player.MaterialVolume.IsEmpty() ? 1 : 0, TEXT("Its material samples no sparse volume texture."));
	Finding(Problems, TEXT("other_sparse_volume"), !Player.MaterialVolume.IsEmpty() && !Volume.IsEmpty() && Player.MaterialVolume != Volume ? 1 : 0,
		FString::Printf(TEXT("Its material samples %s, not this volume."), *Player.MaterialVolume));
	Finding(Problems, TEXT("resolution_mismatch"), Player.Resolution != Sequence.Resolution ? 1 : 0, FString::Printf(TEXT("VolumeResolution %dx%dx%d against the texture's %dx%dx%d: the voxels stretch."),
		Player.Resolution.X, Player.Resolution.Y, Player.Resolution.Z, Sequence.Resolution.X, Sequence.Resolution.Y, Sequence.Resolution.Z));
	const bool bRange = Player.StartFrame >= 0.0 && Player.StartFrame <= Player.EndFrame && Player.EndFrame <= Frames - 1;
	Finding(Problems, TEXT("frame_range"), bRange ? 0 : 1, FString::Printf(TEXT("Frames %.0f to %.0f against the texture's 0 to %d: playback holds or skips."), Player.StartFrame, Player.EndFrame, Frames - 1));
	Finding(Problems, TEXT("frame_rate_zero"), bAnimated && Player.bPlaying && Player.FrameRate <= 0.0 ? 1 : 0, TEXT("Playing at a frame rate of 0: it never advances."));
	Finding(Notes, TEXT("not_playing"), bAnimated && !Player.bPlaying ? 1 : 0, TEXT("An animated volume that is not playing: it shows one frame."));
	Finding(Notes, TEXT("coarse_steps"), Player.StepFactor > Limits.MaxStepFactor ? 1 : 0, FString::Printf(TEXT("StepFactor %.2f: the ray march skips voxels and bands."), Player.StepFactor));
	const FVector Scale = Player.Scale.GetAbs();
	const double Stretch = Scale.GetMin() > 0.0 ? Scale.GetMax() / Scale.GetMin() : 0.0;
	Finding(Notes, TEXT("stretched_voxels"), Stretch > Limits.MaxStretch || Stretch == 0.0 ? 1 : 0, FString::Printf(TEXT("Scale %.2f, %.2f, %.2f: voxels %.1f times longer one way."), Scale.X, Scale.Y, Scale.Z, Stretch));
}
} // namespace

TSharedPtr<FJsonObject> Verify(const FSequence& Sequence, const FPlayer* Player, const FString& Volume, const FLimits& Limits)
{
	using McpFindings::Finding;
	TArray<TSharedPtr<FJsonValue>> Problems, Notes, Rows;
	TArray<FString> EmptyAt, DroppedAt, PoppedAt;
	double Largest = 0.0, Total = 0.0;
	FIntVector UnionMin(MAX_int32), Extent = Sequence.Resolution;
	const int32 Frames = Sequence.Frames.Num();
	for (int32 Index = 0; Index < Frames; ++Index)
	{
		const FFrame& Frame = Sequence.Frames[Index];
		Largest = FMath::Max(Largest, Frame.Bytes);
		Total += Frame.Bytes;
		if (Frame.Pages == 0)
		{
			EmptyAt.Add(FString::Printf(TEXT("frame %d"), Index));
		}
		else
		{
			UnionMin = Lower(UnionMin, Frame.Min);
		}
		if (Index > 0 && Index < Frames - 1)
		{
			const int32 Around = FMath::Min(Sequence.Frames[Index - 1].Pages, Sequence.Frames[Index + 1].Pages);
			if (Frame.Pages > 0 && Around >= 8 && Frame.Pages < Limits.DropRatio * Around)
			{
				DroppedAt.Add(FString::Printf(TEXT("frame %d: %d pages between %d and %d"), Index, Frame.Pages, Sequence.Frames[Index - 1].Pages, Sequence.Frames[Index + 1].Pages));
			}
		}
		if (Index > 0 && Frame.Pages > 0 && Sequence.Frames[Index - 1].Pages > 0)
		{
			const FIntVector Was = Sequence.Frames[Index - 1].Max - Sequence.Frames[Index - 1].Min, Is = Frame.Max - Frame.Min;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				if (FMath::Abs(Is[Axis] - Was[Axis]) > Limits.BoundsJump * FMath::Max(1, Extent[Axis]))
				{
					PoppedAt.Add(FString::Printf(TEXT("frame %d: %c from %d to %d voxels"), Index, TEXT("XYZ")[Axis], Was[Axis], Is[Axis]));
					break;
				}
			}
		}
		if (Index < 120)
		{
			const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetNumberField(TEXT("frame"), Index);
			Row->SetNumberField(TEXT("pages"), Frame.Pages);
			Row->SetNumberField(TEXT("allPages"), Frame.AllPages);
			Row->SetArrayField(TEXT("min"), Triple(Frame.Min));
			Row->SetArrayField(TEXT("max"), Triple(Frame.Max));
			Row->SetNumberField(TEXT("mb"), Mb(Frame.Bytes));
			Rows.Add(MakeShared<FJsonValueObject>(Row));
		}
	}
	const double Pool = Largest * Sequence.PoolFactor;
	Finding(Problems, TEXT("empty_frames"), EmptyAt.Num(), TEXT("Frames with no voxels above the fallback value: the volume blinks out."), EmptyAt);
	Finding(Problems, TEXT("dropped_frames"), DroppedAt.Num(), FString::Printf(TEXT("Frames holding under %.0f%% of both neighbours' pages: a dropped cache frame flickers."), 100.0 * Limits.DropRatio), DroppedAt);
	Finding(Problems, TEXT("over_budget"), Mb(Pool) > Limits.BudgetMb ? 1 : 0, FString::Printf(TEXT("A %.1f MB streaming pool (largest frame %.1f MB times %.1f) over the %.0f MB budget."),
		Mb(Pool), Mb(Largest), Sequence.PoolFactor, Limits.BudgetMb));
	Finding(Notes, TEXT("popping_bounds"), PoppedAt.Num(), FString::Printf(TEXT("Bounds that change by more than %.0f%% of the volume in a frame: the volume pops."), 100.0 * Limits.BoundsJump), PoppedAt);
	Finding(Notes, TEXT("full_precision"), Sequence.bFullPrecision ? 1 : 0, TEXT("32-bit voxels: 16-bit float holds density and temperature and halves the memory."));
	Finding(Notes, TEXT("offset_bounds"), UnionMin.X != MAX_int32 && (UnionMin.X > 0 || UnionMin.Y > 0 || UnionMin.Z > 0) ? 1 : 0,
		FString::Printf(TEXT("The voxels start at %d, %d, %d, not the origin: the page table spends memory on nothing."), UnionMin.X, UnionMin.Y, UnionMin.Z));
	if (Player)
	{
		CheckPlayer(Sequence, *Player, Volume, Limits, Problems, Notes);
	}
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetNumberField(TEXT("frames"), Frames);
	Out->SetArrayField(TEXT("resolution"), Triple(Sequence.Resolution));
	Out->SetNumberField(TEXT("mips"), Sequence.Mips);
	Out->SetStringField(TEXT("formatA"), Sequence.FormatA);
	Out->SetStringField(TEXT("formatB"), Sequence.FormatB);
	Out->SetNumberField(TEXT("largestFrameMb"), Mb(Largest));
	Out->SetNumberField(TEXT("totalMb"), Mb(Total));
	Out->SetNumberField(TEXT("poolMb"), Mb(Pool));
	Out->SetArrayField(TEXT("rows"), Rows);
	return Out;
}
} // namespace McpVolume
