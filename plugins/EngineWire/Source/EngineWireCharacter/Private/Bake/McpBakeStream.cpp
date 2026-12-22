// Copyright (c) 2025 EngineWire Contributors
// bake_mesh_maps one tile at a time: each tile's maps are baked, encoded as their textures store them, proved from
// those bytes and freed before the next tile is baked, so a bake holds one tile's working maps and every tile's encoded
// bytes, never every tile's float maps or a decoded copy of a stored one.

#include "Bake/McpBakeRequest.h"

namespace McpBake
{
namespace
{
/** Bins of the decoded normal error, a thousandth of a degree each, 0 to 180 degrees. */
constexpr int32 BakeAngleBins = 180001;

/** The decode checks on a tile just encoded: its stored normal, read as the engine samples a normal map and turned to
 *  world in the engine's per-pixel frame, against the high's normal; its stored height against the baked one. */
void ProveTile(const FTileMaps& M, double MaxNormalDegrees, FBakeStream& S, const std::atomic<bool>* Stop)
{
	const TArray<uint8>& Normal = S.Blocks[int32(EBakeMap::Normal)].Last();
	const TArray<uint8>& Height = S.Blocks[int32(EBakeMap::Height)].Last();
	const int32 N = M.Normal.W * M.Normal.H;
	for (int32 I = 0; I < N; ++I)
	{
		if (I % M.Normal.W == 0 && Stop && Stop->load(std::memory_order_relaxed)) return;
		if (!M.HitNormal.Filled[I]) continue;
		float Stored[3] = {0.0f, 0.0f, 0.0f};
		DecodeTexel(EBakeMap::Normal, &Normal[I * 4], 1.0, Stored);
		// A normal map (TC_Normalmap) keeps X and Y; the shader rebuilds Z as sqrt(saturate(1 - x^2 - y^2))
		// (Common.ush UnpackNormalMap), then takes x T + y B + z N, normalized, with the frame's vectors as they are
		// interpolated (TransformTangentNormalToWorld).
		const double X = Stored[0], Y = Stored[1], Zt = FMath::Sqrt(FMath::Clamp(1.0 - X * X - Y * Y, 0.0, 1.0));
		const float* F = &M.Frame.Data[I * 9];
		const FVector3d T(F[0], F[1], F[2]), B(F[3], F[4], F[5]), Z(F[6], F[7], F[8]);
		const FVector3d World = (T * X + B * Y + Z * Zt).GetSafeNormal();
		const FVector3d Truth(M.HitNormal.Data[I * 3], M.HitNormal.Data[I * 3 + 1], M.HitNormal.Data[I * 3 + 2]);
		const double Angle = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(World | Truth.GetSafeNormal(), -1.0, 1.0)));
		++S.AngleBins[FMath::Clamp(int32(Angle * 1000.0), 0, BakeAngleBins - 1)];
		S.OverMax += Angle > MaxNormalDegrees ? 1 : 0;
		S.WorstAngle = FMath::Max(S.WorstAngle, Angle);
		float Stored1 = 0.0f;
		DecodeTexel(EBakeMap::Height, &Height[I * 2], S.HeightRange, &Stored1);
		S.HeightError = FMath::Max(S.HeightError, double(FMath::Abs(Stored1 - M.Height.Data[I])));
		S.AoSum += M.Ao.Data[I];
		++S.Decoded;
	}
}
} // namespace

int64 BakeBytes(int32 Resolution, int32 Tiles, bool bBaseColor, bool bCurvatureScaleGiven)
{
	// Per texel: a tile's working maps (24 floats, 27 with BaseColor, and their filled flags), its low triangle and
	// barycentrics, hit flags and the nearest-texel transform; per tile, its encoded bytes (16, 20 with BaseColor) and,
	// while the curvature scale is found from the bake, its curvature and |H|; a texture's source and one block read
	// back while it is written. Fixed, whatever the size: the proof's histogram of decoded normal angles, held through
	// the whole bake, and beside it, while the curvature scale is found, the selection's counts for one 16-bit digit.
	const int64 Texels = int64(Resolution) * Resolution;
	const int64 Working = bBaseColor ? 173 : 160;
	const int64 Kept = (bBaseColor ? 20 : 16) + (bCurvatureScaleGiven ? 0 : 8) + 4;
	const int64 Fixed = int64(sizeof(int64)) * (BakeAngleBins + (bCurvatureScaleGiven ? 0 : 1 << 16));
	return Texels * (Working + Tiles * Kept + 4) + Fixed;
}

bool BakeStream(const FLow& Low, const FHigh& High, const FOptions& O, int32 Tiles, double MaxNormalDegrees, const std::atomic<bool>* Stop,
	TFunctionRef<void(float, const FString&)> Progress, FBakeStream& Out)
{
	auto Stopped = [Stop]() { return Stop && Stop->load(); };
	Out.Resolution = O.Resolution;
	Out.Tiles = Tiles;
	Out.HeightRange = FMath::Max3(O.Front, O.Rear, 1e-6);
	Out.CurvatureScale = O.CurvatureScale;
	Out.AngleBins.Init(0, BakeAngleBins);
	// Without a given scale, curvature is encoded once every tile is baked (the scale is the 98th percentile over all
	// of them): until then each tile keeps its curvature and the hit texels' |H|.
	const bool bDerive = O.CurvatureScale <= 0.0;
	TArray<TArray<float>> Curvature;
	TArray<float> Abs;
	for (int32 Tile = 0; Tile < Tiles; ++Tile)
	{
		Progress(5.0f + 85.0f * Tile / Tiles, FString::Printf(TEXT("baking tile %d of %d"), Tile + 1, Tiles));
		if (Stopped()) return false; // before the tile's maps are made
		FTileMaps M;
		BakeTile(Low, High, O, Tile, M, Stop);
		if (Stopped()) return false;
		Out.Texels += M.Texels;
		Out.Hits += M.Hits;
		for (int32 Map = 0; Map < BakeMapCount; ++Map)
		{
			const EBakeMap Kind = EBakeMap(Map);
			const FBakeImage& Image = MapImage(M, Kind);
			if (Image.W == 0) continue;
			if (Kind == EBakeMap::Curvature && bDerive) Out.Blocks[Map].AddDefaulted();
			else
			{
				TArray<uint8> Block = EncodeMap(Kind, Image, Kind == EBakeMap::Height ? Out.HeightRange : Out.CurvatureScale, Stop);
				if (Stopped()) return false; // the tile's blocks are dropped with the run
				Out.Blocks[Map].Add(MoveTemp(Block));
			}
		}
		ProveTile(M, MaxNormalDegrees, Out, Stop);
		if (Stopped()) return false;
		if (bDerive)
		{
			for (int32 I = 0; I < M.Curvature.Data.Num(); ++I)
				if (M.HitNormal.Filled[I]) Abs.Add(FMath::Abs(M.Curvature.Data[I]));
			Curvature.Add(MoveTemp(M.Curvature.Data));
		}
	}
	if (bDerive)
	{
		if (Stopped()) return false;
		Out.CurvatureScale = CurvatureRange(Abs, Stop);
		Abs.Empty();
		if (Stopped()) return false;
		FBakeImage Image;
		Image.W = Image.H = O.Resolution;
		Image.C = 1;
		for (int32 Tile = 0; Tile < Tiles; ++Tile)
		{
			if (Stopped()) return false;
			Image.Data = MoveTemp(Curvature[Tile]);
			Out.Blocks[int32(EBakeMap::Curvature)][Tile] = EncodeMap(EBakeMap::Curvature, Image, Out.CurvatureScale, Stop);
			Image.Data.Empty();
		}
	}
	return !Stopped();
}
} // namespace McpBake
