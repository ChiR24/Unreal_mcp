// Copyright (c) 2025 EngineWire Contributors
//
// verify_groom: the checks on a groom's strands. Each group must hold strands of at least two points and some length
// with a width; a simulated group needs guides to follow. Given the mesh it grows on, a root must sit on the surface
// and the strand must end outside it. Kinks (sharp turns between segments) and strands of few points are noted: both
// make the simulation pop.

#include "Groom/McpGroom.h"

#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpGroom
{
namespace
{
constexpr int32 SurfaceSamples = 5000;  // strands checked against the surface, spread over the group

struct FTally
{
	int32 Points = 0, Degenerate = 0, Kinked = 0, Floating = 0, Buried = 0, Checked = 0, Failed = 0;
	double Length = 0.0, MaxLength = 0.0, RootWidth = 0.0, TipWidth = 0.0, MaxRadius = 0.0, MaxGap = 0.0;
};

FTally Tally(const FStrands& Strands, const FSurface* Surface, const FLimits& Limits)
{
	FTally Out;
	const double CosKink = FMath::Cos(FMath::DegreesToRadians(Limits.KinkDeg));
	const int32 Samples = Surface ? FMath::Min(Strands.Num(), SurfaceSamples) : 0;
	int32 Sample = 0;
	int32 Offset = 0;
	for (int32 Strand = 0; Strand < Strands.Num(); Offset += Strands.Counts[Strand++])
	{
		const int32 Count = Strands.Counts[Strand];
		double Length = 0.0;
		bool bKink = false;
		for (int32 Point = Offset + 1; Point < Offset + Count; ++Point)
		{
			const FVector3f Segment = Strands.Points[Point] - Strands.Points[Point - 1];
			Length += Segment.Size();
			if (Point > Offset + 1)
			{
				const FVector3f Before = (Strands.Points[Point - 1] - Strands.Points[Point - 2]).GetSafeNormal();
				bKink |= !Before.IsZero() && FVector3f::DotProduct(Before, Segment.GetSafeNormal()) < CosKink;
			}
		}
		for (int32 Point = Offset; Point < Offset + Count && Point < Strands.Radius.Num(); ++Point)
		{
			Out.MaxRadius = FMath::Max(Out.MaxRadius, static_cast<double>(Strands.Radius[Point]));
		}
		Out.Points += Count;
		Out.Degenerate += Count < 2 || Length < Limits.MinLengthCm ? 1 : 0;
		Out.Kinked += bKink ? 1 : 0;
		Out.Length += Length;
		Out.MaxLength = FMath::Max(Out.MaxLength, Length);
		if (Count > 0 && Offset + Count <= Strands.Radius.Num())
		{
			Out.RootWidth += 2.0 * Strands.Radius[Offset];
			Out.TipWidth += 2.0 * Strands.Radius[Offset + Count - 1];
		}
		// Spread the fixed budget over the group, including both ends. A short group is checked in full.
		if (Sample < Samples && Strand == static_cast<int64>(Sample) * (Strands.Num() - 1) / FMath::Max(1, Samples - 1))
		{
			++Sample;
			if (Count == 0) continue;
			const double Gap = FMath::Abs(Surface->Nearest(Strands.Points[Offset]));
			const double Tip = Count > 1 ? Surface->Nearest(Strands.Points[Offset + Count - 1]) : 0.0;
			if (!FMath::IsFinite(Gap) || !FMath::IsFinite(Tip) || Gap == TNumericLimits<double>::Max() || Tip == TNumericLimits<double>::Max())
			{
				++Out.Failed;
				continue;
			}
			++Out.Checked;
			Out.MaxGap = FMath::Max(Out.MaxGap, Gap);
			Out.Floating += Gap > Limits.RootGapCm ? 1 : 0;
			Out.Buried += Tip < -Limits.RootGapCm ? 1 : 0;
		}
	}
	return Out;
}

double Round(double Value, double Step = 0.1) { return McpFindings::Round(Value, Step); }
} // namespace

TSharedPtr<FJsonObject> Verify(const TArray<FGroup>& Groups, const FSurface* Surface, const FLimits& Limits)
{
	TMap<FString, TArray<FString>> At;
	const auto Add = [&At](const TCHAR* Check, const FString& Place) { At.FindOrAdd(Check).Add(Place); };
	TArray<TSharedPtr<FJsonValue>> Rows;
	int32 Strands = 0;
	for (const FGroup& Group : Groups)
	{
		const FTally T = Tally(Group.Strands, Surface, Limits);
		const int32 N = Group.Strands.Num();
		Strands += N;
		if (N == 0)
		{
			Add(TEXT("empty_group"), Group.Name);
		}
		if (T.Degenerate > 0)
		{
			Add(TEXT("degenerate_strands"), FString::Printf(TEXT("%s: %d of %d strands have under two points or no length"), *Group.Name, T.Degenerate, N));
		}
		if (N > 0 && T.MaxRadius <= 0.0)
		{
			Add(TEXT("zero_width"), FString::Printf(TEXT("%s: every strand is 0 wide and draws nothing"), *Group.Name));
		}
		if (T.Floating > 0)
		{
			Add(TEXT("floating_roots"), FString::Printf(TEXT("%s: %d of %d roots checked are off the surface, up to %.1f cm"), *Group.Name, T.Floating, T.Checked, T.MaxGap));
		}
		if (T.Checked > 0 && T.Buried > Limits.BuriedShare * T.Checked)
		{
			Add(TEXT("buried_strands"), FString::Printf(TEXT("%s: %d of %d strands checked end inside the mesh"), *Group.Name, T.Buried, T.Checked));
		}
		if (T.Failed > 0) Add(TEXT("surface_query_failed"), Group.Name);
		if (Group.bSimulate && Group.bMissingImportedGuides)
		{
			Add(TEXT("missing_guides"), FString::Printf(TEXT("%s: simulated on imported guides, but the groom holds none"), *Group.Name));
		}
		if (T.Kinked > 0)
		{
			Add(TEXT("kinked_strands"), FString::Printf(TEXT("%s: %d strands turn sharper than %.0f degrees"), *Group.Name, T.Kinked, Limits.KinkDeg));
		}
		if (N > 0 && T.Points < 4 * N)
		{
			Add(TEXT("coarse_strands"), FString::Printf(TEXT("%s: %.1f points a strand"), *Group.Name, static_cast<double>(T.Points) / N));
		}
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("group"), Group.Name);
		Row->SetNumberField(TEXT("strands"), N);
		if (Group.Guides != INDEX_NONE) Row->SetNumberField(TEXT("guides"), Group.Guides);
		Row->SetStringField(TEXT("guideSource"), Group.GuideSource);
		Row->SetNumberField(TEXT("points"), T.Points);
		Row->SetNumberField(TEXT("avgLengthCm"), N ? Round(T.Length / N) : 0.0);
		Row->SetNumberField(TEXT("maxLengthCm"), Round(T.MaxLength));
		Row->SetNumberField(TEXT("rootWidthMm"), N ? Round(10.0 * T.RootWidth / N, 0.001) : 0.0);
		Row->SetNumberField(TEXT("tipWidthMm"), N ? Round(10.0 * T.TipWidth / N, 0.001) : 0.0);
		Row->SetBoolField(TEXT("simulated"), Group.bSimulate);
		if (Surface)
		{
			Row->SetNumberField(TEXT("checkedOnSurface"), T.Checked);
			if (T.Checked > 0) Row->SetNumberField(TEXT("maxRootGapCm"), Round(T.MaxGap, 0.01));
			Row->SetNumberField(TEXT("buried"), T.Buried);
		}
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}

	TArray<TSharedPtr<FJsonValue>> Problems, Notes;
	const auto Report = [&At](TArray<TSharedPtr<FJsonValue>>& Into, const TCHAR* Check, const FString& Text)
	{
		const TArray<FString>* Places = At.Find(Check);
		McpFindings::Finding(Into, Check, Places ? Places->Num() : 0, Text, Places ? *Places : TArray<FString>());
	};
	// A hair description that does not build (or holds nothing) yields no groups: nothing checked is no "ok".
	McpFindings::Finding(Problems, TEXT("no_groups"), Groups.IsEmpty() ? 1 : 0, TEXT("The groom's hair description built no groups (it does not build, or holds no strands): nothing could be checked."));
	Report(Problems, TEXT("empty_group"), TEXT("Groups with no strands."));
	Report(Problems, TEXT("degenerate_strands"), TEXT("Strands with under two points or no length: they draw nothing and break interpolation."));
	Report(Problems, TEXT("zero_width"), TEXT("Groups whose strands have no width."));
	Report(Problems, TEXT("floating_roots"), TEXT("Roots off the mesh surface: the hair floats when bound to it."));
	Report(Problems, TEXT("buried_strands"), TEXT("Strands ending inside the mesh: they show through and the simulation pushes them out."));
	Report(Problems, TEXT("missing_guides"), TEXT("Simulated groups set to use imported guides but holding none."));
	Report(Problems, TEXT("surface_query_failed"), TEXT("Not all sampled points could be measured against the mesh."));
	Report(Notes, TEXT("kinked_strands"), TEXT("Strands with sharp turns: they pop in the simulation."));
	Report(Notes, TEXT("coarse_strands"), TEXT("Groups with under four points a strand: curls and the simulation need more."));
	McpFindings::Finding(Notes, TEXT("no_surface"), Surface ? 0 : 1, TEXT("No mesh given: roots and buried strands were not checked."));

	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetNumberField(TEXT("groups"), Groups.Num());
	Out->SetNumberField(TEXT("strands"), Strands);
	Out->SetArrayField(TEXT("rows"), Rows);
	return Out;
}
} // namespace McpGroom
