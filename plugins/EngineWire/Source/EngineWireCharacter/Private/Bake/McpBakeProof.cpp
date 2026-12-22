// Copyright (c) 2025 EngineWire Contributors

#include "Bake/McpBakeProof.h"

#include "Dom/JsonObject.h"
#include "McpCharJson.h"

namespace McpBake
{
TSharedPtr<FJsonObject> Prove(const FLow& Low, const FBakeStream& Stream, bool bRepacked, double MinCoverage, double MaxNormalDegrees, const TSharedPtr<FJsonObject>& Report,
	int32& OutFailed, const std::atomic<bool>* Stop)
{
	auto Stopped = [Stop]() { return Stop && Stop->load(std::memory_order_relaxed); };
	TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
	OutFailed = 0;
	auto Add = [&](const TCHAR* Name, int32 Checked, int32 Failed, const FString& Text)
	{
		OutFailed += Failed;
		Rules->SetObjectField(Name, McpCharJson::Rule(Checked, Failed, Text));
	};
	const int32 R = Stream.Resolution;
	// The charts of the mesh as rendered (its own UVs, read back from the engine's build).
	TArray<FVector3d> Pos;
	TArray<FVector2d> Uv;
	for (int32 C = 0; C < Low.Indices.Num(); ++C)
	{
		if ((C & 65535) == 0 && Stopped()) return Rules;
		Pos.Add(Low.Positions[Low.Indices[C]]);
		Uv.Add(Low.Uvs[Low.Indices[C]]);
	}
	const TArray<FChart> Charts = FindCharts(Pos, Uv, Stop);
	if (Stopped()) return Rules;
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
	for (int32 Tile = 0; Tile < Stream.Tiles; ++Tile)
	{
		if (Stopped()) return Rules;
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
				}, Stop);
	}
	Add(TEXT("no_overlap"), Claimed, Overlap, FString::Printf(TEXT("%d texels claimed by a second chart of %d"), Overlap, Claimed));
	// coverage: texels whose ray met the high mesh.
	const int64 Texels = Stream.Texels, Hits = Stream.Hits;
	const double Coverage = Texels ? double(Hits) / Texels : 0.0;
	Add(TEXT("coverage"), int32(Texels), Coverage >= MinCoverage ? 0 : int32(Texels - Hits), FString::Printf(TEXT("%.4f of %lld texels found the high mesh (at least %.4f)"), Coverage, Texels, MinCoverage));
	Report->SetNumberField(TEXT("coverage"), Coverage);
	// normal_decode and height_decode: each tile's encoded maps, decoded as a shader would, against what was baked
	// (gathered as the tiles were baked). The 99th percentile is read from the error's thousandth-of-a-degree bins;
	// whether it holds is counted exactly (it holds when no more than N - 1 - k errors exceed the limit).
	const int64 Decoded = Stream.Decoded;
	const int64 K = FMath::Min(Decoded - 1, int64(0.99 * double(Decoded)));
	double P99 = 0.0;
	for (int64 Bin = 0, Seen = 0; Decoded > 0 && Bin < Stream.AngleBins.Num(); ++Bin)
	{
		Seen += Stream.AngleBins[Bin];
		if (Seen > K)
		{
			P99 = FMath::Min(Stream.WorstAngle, double(Bin) / 1000.0);
			break;
		}
	}
	const bool bNormal = Decoded > 0 && Stream.OverMax <= Decoded - 1 - K;
	Add(TEXT("normal_decode"), int32(Decoded), bNormal ? 0 : 1, FString::Printf(TEXT("stored normal map decoded in the engine's tangent frame against the high's normal: p99 %.3f deg, max %.3f deg (p99 at most %.2f)"), P99, Stream.WorstAngle, MaxNormalDegrees));
	const double HeightStep = 2.0 * Stream.HeightRange / 65535.0;
	Add(TEXT("height_decode"), int32(Decoded), Stream.HeightError <= HeightStep ? 0 : 1, FString::Printf(TEXT("stored height off the baked one by at most %.6f cm (one 16-bit step is %.6f cm)"), Stream.HeightError, HeightStep));
	Report->SetNumberField(TEXT("normalErrorP99"), P99);
	Report->SetNumberField(TEXT("meanAo"), Decoded ? Stream.AoSum / double(Decoded) : 0.0);
	return Rules;
}

void ProveStored(const TSharedPtr<FJsonObject>& Rules, int32 Textures, int32 Tiles, int32& InOutFailed)
{
	const int32 Failed = Textures >= 6 ? 0 : 1;
	InOutFailed += Failed;
	Rules->SetObjectField(TEXT("stored"), McpCharJson::Rule(Textures, Failed, FString::Printf(TEXT("%d textures read back with a block per tile (%d tiles), each holding the bytes encoded"), Textures, Tiles)));
}
} // namespace McpBake
