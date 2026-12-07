// Copyright (c) 2025 EngineWire Contributors

#include "Bake/McpBakeProof.h"

#include "Dom/JsonObject.h"
#include "McpCharJson.h"

namespace McpBake
{
namespace
{
double Percentile(TArray<double>& V, double Q)
{
	if (V.Num() == 0) return 0.0;
	V.Sort();
	return V[FMath::Min(V.Num() - 1, int32(Q * V.Num()))];
}
} // namespace

TSharedPtr<FJsonObject> Prove(const FLow& Low, const TArray<FTileMaps>& Maps, const TArray<TArray<FBakeImage>>& Stored, bool bRepacked, double HeightRange, double MinCoverage,
	double MaxNormalDegrees, const TSharedPtr<FJsonObject>& Report, int32& OutFailed)
{
	TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
	OutFailed = 0;
	auto Add = [&](const TCHAR* Name, int32 Checked, int32 Failed, const FString& Text)
	{
		OutFailed += Failed;
		Rules->SetObjectField(Name, McpCharJson::Rule(Checked, Failed, Text));
	};
	const int32 R = Maps[0].Normal.W;
	// The charts of the mesh as rendered (its own UVs, read back from the engine's build).
	TArray<FVector3d> Pos;
	TArray<FVector2d> Uv;
	for (const int32 I : Low.Indices)
	{
		Pos.Add(Low.Positions[I]);
		Uv.Add(Low.Uvs[I]);
	}
	const TArray<FChart> Charts = FindCharts(Pos, Uv);
	// texel_density: every chart at the same texels per cm (area-weighted spread across charts).
	double W = 0.0, Sum = 0.0, Sum2 = 0.0;
	for (const FChart& C : Charts)
	{
		if (C.SurfaceArea <= 0.0) continue;
		const double D = R * FMath::Sqrt(C.UvArea / C.SurfaceArea);
		W += C.SurfaceArea;
		Sum += C.SurfaceArea * D;
		Sum2 += C.SurfaceArea * D * D;
	}
	const double Mean = W > 0.0 ? Sum / W : 0.0;
	const double ChartCv = Mean > 0.0 ? FMath::Sqrt(FMath::Max(0.0, Sum2 / W - Mean * Mean)) / Mean : 0.0;
	Report->SetNumberField(TEXT("chartDensityCv"), ChartCv);
	if (bRepacked) Add(TEXT("texel_density"), Charts.Num(), ChartCv <= 0.02 ? 0 : 1, FString::Printf(TEXT("%d charts at %.3f texels/cm, spread %.4f across charts (at most 0.02)"), Charts.Num(), Mean, ChartCv));
	// no_overlap: no texel centre inside two charts.
	int32 Overlap = 0, Claimed = 0;
	for (int32 Tile = 0; Tile < Maps.Num(); ++Tile)
	{
		TArray<int32> Owner;
		Owner.Init(INDEX_NONE, R * R);
		for (int32 C = 0; C < Charts.Num(); ++C)
			for (const int32 T : Charts[C].Triangles)
				Rasterize((Uv[T * 3] - FVector2d(Tile, 0)) * R, (Uv[T * 3 + 1] - FVector2d(Tile, 0)) * R, (Uv[T * 3 + 2] - FVector2d(Tile, 0)) * R, R, [&](int32 X, int32 Y, const FVector3d&)
				{
					int32& O = Owner[Y * R + X];
					if (O == INDEX_NONE) ++Claimed;
					else if (O != C) ++Overlap;
					O = C;
				});
	}
	Add(TEXT("no_overlap"), Claimed, Overlap, FString::Printf(TEXT("%d texels claimed by a second chart of %d"), Overlap, Claimed));
	// coverage: texels whose ray met the high mesh.
	int32 Texels = 0, Hits = 0;
	for (const FTileMaps& M : Maps)
	{
		Texels += M.Texels;
		Hits += M.Hits;
	}
	const double Coverage = Texels ? double(Hits) / Texels : 0.0;
	Add(TEXT("coverage"), Texels, Coverage >= MinCoverage ? 0 : Texels - Hits, FString::Printf(TEXT("%.4f of %d texels found the high mesh (at least %.4f)"), Coverage, Texels, MinCoverage));
	Report->SetNumberField(TEXT("coverage"), Coverage);
	// normal_decode and height_decode: the stored maps, decoded as a shader would, against what was baked.
	TArray<double> Angles;
	double HeightError = 0.0, AoSum = 0.0;
	for (int32 Tile = 0; Tile < Maps.Num() && Stored.Num() == 6 && Stored[0].Num() == Maps.Num() && Stored[4].Num() == Maps.Num(); ++Tile)
	{
		const FTileMaps& M = Maps[Tile];
		for (int32 I = 0; I < R * R; ++I)
		{
			if (!M.HitNormal.Filled[I]) continue;
			const float* S = &Stored[0][Tile].Data[I * 3];
			const float* F = &M.Frame.Data[I * 9];
			const FVector3d T(F[0], F[1], F[2]), B(F[3], F[4], F[5]), N(F[6], F[7], F[8]);
			const FVector3d World = (T * S[0] + B * S[1] + N * S[2]).GetSafeNormal();
			const FVector3d Truth(M.HitNormal.Data[I * 3], M.HitNormal.Data[I * 3 + 1], M.HitNormal.Data[I * 3 + 2]);
			Angles.Add(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(World | Truth.GetSafeNormal(), -1.0, 1.0))));
			HeightError = FMath::Max(HeightError, double(FMath::Abs(Stored[4][Tile].Data[I] - M.Height.Data[I])));
			AoSum += M.Ao.Data[I];
		}
	}
	const int32 Decoded = Angles.Num();
	double Worst = 0.0;
	for (const double A : Angles) Worst = FMath::Max(Worst, A);
	const double P99 = Percentile(Angles, 0.99);
	Add(TEXT("normal_decode"), Decoded, Decoded > 0 && P99 <= MaxNormalDegrees ? 0 : 1, FString::Printf(TEXT("stored normal map decoded in the engine's tangent frame against the high's normal: p99 %.3f deg, max %.3f deg (p99 at most %.2f)"), P99, Worst, MaxNormalDegrees));
	const double HeightStep = 2.0 * HeightRange / 65535.0;
	Add(TEXT("height_decode"), Decoded, HeightError <= HeightStep ? 0 : 1, FString::Printf(TEXT("stored height off the baked one by at most %.6f cm (one 16-bit step is %.6f cm)"), HeightError, HeightStep));
	int32 BadStore = 0;
	for (const TArray<FBakeImage>& Map : Stored) BadStore += Map.Num() == Maps.Num() ? 0 : 1;
	Add(TEXT("stored"), Stored.Num(), Stored.Num() == 6 ? BadStore : 1, FString::Printf(TEXT("%d textures read back with a block per tile (%d tiles)"), Stored.Num() - BadStore, Maps.Num()));
	Report->SetNumberField(TEXT("normalErrorP99"), P99);
	Report->SetNumberField(TEXT("meanAo"), Decoded ? AoSum / Decoded : 0.0);
	return Rules;
}
} // namespace McpBake
