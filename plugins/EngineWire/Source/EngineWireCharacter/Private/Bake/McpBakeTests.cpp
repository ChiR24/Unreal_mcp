// Copyright (c) 2025 EngineWire Contributors

#include "Bake/McpBake.h"
#include "Bake/McpBakeRequest.h"
#include "Sculpt/McpSculpt.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Math/RandomStream.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBakeTest, "EngineWire.Character.Bake", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpBakeTest::RunTest(const FString& Parameters)
{
	using namespace McpBake;
	// The smallest rectangle round a turned 4 x 1 rectangle is that rectangle, lying flat.
	TArray<FVector2d> Box;
	const double Tilt = 0.4;
	for (const FVector2d& P : {FVector2d(0, 0), FVector2d(4, 0), FVector2d(4, 1), FVector2d(0, 1), FVector2d(2, 0.5)})
		Box.Add(FVector2d(P.X * FMath::Cos(Tilt) - P.Y * FMath::Sin(Tilt), P.X * FMath::Sin(Tilt) + P.Y * FMath::Cos(Tilt)));
	FVector2d Min, Size;
	MinAreaRect(Box, Min, Size);
	TestTrue(FString::Printf(TEXT("min-area rectangle 4 x 1 (%.4f x %.4f)"), Size.X, Size.Y), FMath::IsNearlyEqual(Size.X, 4.0, 1e-9) && FMath::IsNearlyEqual(Size.Y, 1.0, 1e-9));
	// Two separate quads, one 10 x 10 cm and one 30 x 30 cm, both mapped to the same UV square: two charts, at one
	// density after packing.
	TArray<FVector3d> Pos;
	TArray<FVector2d> Uv;
	auto Quad = [&](double S, double Z)
	{
		const FVector3d P[4] = {FVector3d(0, 0, Z), FVector3d(S, 0, Z), FVector3d(S, S, Z), FVector3d(0, S, Z)};
		const FVector2d U[4] = {FVector2d(0, 0), FVector2d(1, 0), FVector2d(1, 1), FVector2d(0, 1)};
		for (const int32 I : {0, 1, 2, 0, 2, 3})
		{
			Pos.Add(P[I]);
			Uv.Add(U[I]);
		}
	};
	Quad(10.0, 0.0);
	Quad(30.0, 50.0);
	TArray<FChart> Charts = FindCharts(Pos, Uv);
	TestEqual(TEXT("two charts"), Charts.Num(), 2);
	TestTrue(TEXT("before packing the densities differ threefold"), DensityCv(Pos, Uv, 512) > 0.3);
	const double Scale = FitScale(Charts, 1, 4.0 / 512, 512);
	TestTrue(TEXT("a scale fits one tile"), Scale > 0.0);
	for (const FChart& C : Charts)
		for (const int32 T : C.Triangles)
			for (int32 K = 0; K < 3; ++K) Uv[T * 3 + K] = PackedUv(C, Scale, Uv[T * 3 + K]);
	TestTrue(FString::Printf(TEXT("after packing one density (cv %.6f)"), DensityCv(Pos, Uv, 512)), DensityCv(Pos, Uv, 512) < 1e-6);
	bool bInside = true;
	for (const FVector2d& P : Uv) bInside &= P.X >= 0.0 && P.X <= 1.0 && P.Y >= 0.0 && P.Y <= 1.0;
	TestTrue(TEXT("every packed UV lies on the tile"), bInside);
	TestTrue(TEXT("the best scale fills a good share of the tile"), Scale * Scale * (100.0 + 900.0) > 0.4);
	// Shapes, not rectangles: eight separate right triangles fill at most half the tile as rectangles; turned and
	// dropped onto the horizon, pairs close into squares.
	TArray<FVector3d> TriPos;
	TArray<FVector2d> TriUv;
	for (int32 I = 0; I < 8; ++I)
	{
		const double Z = 20.0 * I;
		TriPos.Append({FVector3d(0, 0, Z), FVector3d(10, 0, Z), FVector3d(0, 10, Z)});
		TriUv.Append({FVector2d(0, 0), FVector2d(1, 0), FVector2d(0, 1)});
	}
	TArray<FChart> Triangles = FindCharts(TriPos, TriUv);
	const double TriScale = FitScale(Triangles, 1, 2.0 / 512, 512);
	const double Fill = TriScale * TriScale * 8 * 50.0;
	TestTrue(FString::Printf(TEXT("eight triangles fill %.3f of the tile, past the half rectangles allow"), Fill), Triangles.Num() == 8 && Fill > 0.6);
	for (const FChart& C : Triangles)
		for (const int32 T : C.Triangles)
			for (int32 K = 0; K < 3; ++K) TriUv[T * 3 + K] = PackedUv(C, TriScale, TriUv[T * 3 + K]);
	bool bApart = true;
	for (int32 A = 0; A < 8; ++A)
		for (int32 B = A + 1; B < 8; ++B)
			for (int32 K = 0; K < 3; ++K)
			{
				// No corner of one triangle inside another (barycentric test with a little slack).
				const FVector2d P = TriUv[B * 3 + K], P0 = TriUv[A * 3], P1 = TriUv[A * 3 + 1], P2 = TriUv[A * 3 + 2];
				const double D = (P1.Y - P2.Y) * (P0.X - P2.X) + (P2.X - P1.X) * (P0.Y - P2.Y);
				const double W0 = ((P1.Y - P2.Y) * (P.X - P2.X) + (P2.X - P1.X) * (P.Y - P2.Y)) / D;
				const double W1 = ((P2.Y - P0.Y) * (P.X - P2.X) + (P0.X - P2.X) * (P.Y - P2.Y)) / D;
				bApart &= !(W0 > 1e-6 && W1 > 1e-6 && 1.0 - W0 - W1 > 1e-6);
			}
	TestTrue(TEXT("no packed triangle reaches into another"), bApart);
	// A strip a thousand times longer than wide: at the scales where it spans many tiles no turn of it fits (each is
	// refused before its columns are made), and it packs lying along the tile at the scale that fits.
	TArray<FVector3d> StripPos = {FVector3d(0, 0, 0), FVector3d(1000, 0, 0), FVector3d(1000, 1, 0), FVector3d(0, 0, 0), FVector3d(1000, 1, 0), FVector3d(0, 1, 0)};
	TArray<FVector2d> StripUv = {FVector2d(0, 0), FVector2d(1, 0), FVector2d(1, 0.001), FVector2d(0, 0), FVector2d(1, 0.001), FVector2d(0, 0.001)};
	TArray<FChart> Strip = FindCharts(StripPos, StripUv);
	TestFalse(TEXT("a strip 100 tiles long fits no turn"), Pack(Strip, 0.1, 1, 2.0 / 512, 512));
	const double StripScale = FitScale(Strip, 1, 2.0 / 512, 512);
	TestTrue(FString::Printf(TEXT("the strip packs at %.6f, nearly a tile long"), StripScale), StripScale * 1000.0 > 0.9 && StripScale * 1000.0 <= 1.0);
	// Mean curvature of a radius-30 sphere is 1/30 with the normal outward.
	McpSculpt::FStroke Ball;
	Ball.Points = {FVector3d::ZeroVector};
	Ball.Radii = {30.0};
	McpSculpt::FGrid Grid;
	Grid.Init(Ball.Bounds(), 1.5, 4, 5.0f);
	McpSculpt::ApplyStroke(Ball, 5.0, Grid);
	McpSpatial::FMesh Sphere = McpSculpt::Extract(Grid);
	const TArray<TArray<int32>> Rings = McpSculpt::Rings(Sphere);
	McpSculpt::Smooth(Sphere.Positions, Rings, 10, 0.5, McpSculpt::TaubinMu(0.5, 0.1));
	TArray<FVector3d> Normals;
	for (const FVector3d& P : Sphere.Positions) Normals.Add(P.GetSafeNormal());
	TArray<double> H = MeanCurvature(Sphere.Positions, Sphere.Indices, Normals);
	H.Sort();
	const double Median = H[H.Num() / 2];
	TestTrue(FString::Printf(TEXT("sphere mean curvature %.5f near 1/30"), Median), FMath::Abs(Median - 1.0 / 30.0) < 0.1 / 30.0);
	// Cosine-weighted directions: the mean cosine is 2/3, all in the upper hemisphere.
	double Cos = 0.0;
	bool bUp = true;
	for (int32 I = 0; I < 256; ++I)
	{
		const FVector3d D = CosineDirection(I, 256, 0.7);
		Cos += D.Z / 256.0;
		bUp &= D.Z >= 0.0 && FMath::IsNearlyEqual(D.Size(), 1.0, 1e-9);
	}
	TestTrue(FString::Printf(TEXT("mean cosine %.4f is 2/3"), Cos), FMath::Abs(Cos - 2.0 / 3.0) < 0.01 && bUp);
	// Dilation: a filled texel spreads ring by ring; ID dilation copies, never blends.
	FBakeImage Image;
	Image.Init(5, 5, 1);
	*Image.At(2, 2) = 1.0f;
	Image.Filled[2 * 5 + 2] = 1;
	*Image.At(0, 0) = 3.0f;
	Image.Filled[0] = 1;
	Dilate(Image, 1, true);
	TestTrue(TEXT("ring one is filled"), Image.Filled[1 * 5 + 1] == 1 && Image.Filled[3 * 5 + 3] == 1);
	TestTrue(TEXT("nearest dilation copies a neighbour's value"), *Image.At(1, 1) == 3.0f || *Image.At(1, 1) == 1.0f);
	TestTrue(TEXT("ring two is not yet filled"), Image.Filled[4 * 5 + 4] == 0);
	TestTrue(TEXT("ID colours differ"), !IdColor(0).Equals(IdColor(1), 0.05f));
	// Past the padding: every texel names a filled texel at the least Euclidean distance (checked against all of them),
	// and takes its value, so no mip blends empty black into a chart.
	FBakeImage Gutter;
	Gutter.Init(37, 23, 2);
	FRandomStream Seeds(7);
	TArray<int32> Sites;
	for (int32 I = 0; I < Gutter.W * Gutter.H; ++I)
		if (Seeds.FRand() < 0.04f)
		{
			Gutter.Filled[I] = 1;
			Gutter.Data[I * 2] = float(I), Gutter.Data[I * 2 + 1] = 1.0f;
			Sites.Add(I);
		}
	const TArray<int32> Nearest = NearestFilled(Gutter);
	bool bExact = Sites.Num() > 0;
	for (int32 I = 0; I < Gutter.W * Gutter.H && bExact; ++I)
	{
		auto D2 = [&](int32 J) { const int32 Dx = J % Gutter.W - I % Gutter.W, Dy = J / Gutter.W - I / Gutter.W; return Dx * Dx + Dy * Dy; };
		int32 Best = MAX_int32;
		for (const int32 J : Sites) Best = FMath::Min(Best, D2(J));
		bExact = Nearest[I] != INDEX_NONE && Gutter.Filled[Nearest[I]] && D2(Nearest[I]) == Best;
	}
	TestTrue(FString::Printf(TEXT("every texel's nearest filled texel is exact (%d sites)"), Sites.Num()), bExact);
	FillEmpty(Gutter, Nearest);
	bool bCopied = true;
	for (int32 I = 0; I < Gutter.W * Gutter.H; ++I)
		bCopied &= Gutter.Data[I * 2] == float(Nearest[I]) && Gutter.Data[I * 2 + 1] == 1.0f;
	TestTrue(TEXT("every empty texel holds its nearest filled texel's value"), bCopied);
	// A stop already set: the dilation, the fill and the curvature selection end before their work.
	const std::atomic<bool> Stopped(true);
	FBakeImage Held;
	Held.Init(4, 3, 1);
	Held.Filled[0] = 1;
	*Held.At(0, 0) = 5.0f;
	Dilate(Held, 2, false, &Stopped);
	TestTrue(TEXT("a stopped dilation fills nothing"), Held.Filled[1] == 0 && *Held.At(1, 0) == 0.0f);
	FillEmpty(Held, NearestFilled(Held), &Stopped);
	TestTrue(TEXT("a stopped fill copies nothing"), *Held.At(1, 0) == 0.0f && *Held.At(3, 2) == 0.0f);
	TestEqual(TEXT("a stopped encode keeps no part of its block"), EncodeMap(EBakeMap::Ao, Held, 1.0, &Stopped).Num(), 0);
	TestEqual(TEXT("an encode runs to its end"), EncodeMap(EBakeMap::Ao, Held, 1.0).Num(), 12);
	// A stop set once the work has begun: a triangle over the whole tile ends with the row it was set in.
	std::atomic<bool> Midway(false);
	int32 Rows = 0, LastRow = -1;
	Rasterize(FVector2d(-1, -1), FVector2d(130, -1), FVector2d(-1, 130), 64, [&](int32, int32 Y, const FVector3d&)
	{
		Rows += Y != LastRow ? 1 : 0;
		LastRow = Y;
		if (Y == 3) Midway = true;
	}, &Midway);
	TestEqual(TEXT("a rasterization stopped in its fourth row covers four of 64 rows"), Rows, 4);
	// The curvature scale is the 98th percentile a selection in place finds, over zeros, ties and values spread across
	// nine decades, past one block of 65536 texels.
	FRandomStream Spread(11);
	for (const int32 N : {1, 7, 1000, 70000})
	{
		TArray<float> Abs;
		for (int32 I = 0; I < N; ++I) Abs.Add(I % 5 == 0 ? 0.0f : I % 7 == 0 ? 0.25f : Spread.FRand() * FMath::Pow(10.0f, Spread.FRandRange(-6.0f, 3.0f)));
		TArray<float> Sorted = Abs;
		Sorted.Sort();
		const double Expected = FMath::Max(1e-6, double(Sorted[FMath::Min(N - 1, int32(0.98 * N))]));
		TestEqual(FString::Printf(TEXT("the 98th percentile of %d texels"), N), CurvatureRange(Abs), Expected);
		if (N == 70000) TestEqual(TEXT("a stopped selection answers 1"), CurvatureRange(Abs, &Stopped), 1.0);
	}
	FBakeImage Blank;
	Blank.Init(4, 3, 1);
	TestTrue(TEXT("an image with nothing filled names no texel"), !NearestFilled(Blank).ContainsByPredicate([](int32 J) { return J != INDEX_NONE; }));
	// The high surface nearest the texel along its normal, not the first a ray from the cage meets: a crease 0.2 out
	// with a bump 2 out over it keeps the crease, and a surface 0.3 in reads -0.3.
	auto Plane = [](McpSpatial::FMesh& M, double Z, int32 Group)
	{
		const int32 B = M.Positions.Num();
		for (const FVector3d& C : {FVector3d(-5, -5, Z), FVector3d(5, -5, Z), FVector3d(5, 5, Z), FVector3d(-5, 5, Z)}) M.Positions.Add(C);
		for (const int32 I : {0, 1, 2, 0, 2, 3}) M.Indices.Add(B + I);
		M.TriGroups.Append({Group, Group});
	};
	McpSpatial::FMesh Crease, Under;
	Plane(Crease, 0.2, 0);
	Plane(Crease, 2.0, 1);
	Plane(Under, -0.3, 2);
	double Height = 0.0;
	int32 Tri = INDEX_NONE;
	FVector3d Bary;
	const FVector3d At(0.5, 0.25, 0.0), Up(0, 0, 1);
	const FHigh CreaseHigh(Crease), UnderHigh(Under);
	TestTrue(TEXT("an index built to its end"), CreaseHigh.Built());
	TestFalse(TEXT("a stopped index is left unbuilt"), FHigh(Crease, &Stopped).Built());
	const bool bCrease = CreaseHigh.NearestAlong(At, Up, 3.0, 3.0, Height, Tri, Bary);
	TestTrue(FString::Printf(TEXT("the crease under the bump is the nearest (h %.4f)"), Height), bCrease && FMath::IsNearlyEqual(Height, 0.2, 1e-9));
	TestEqual(TEXT("the crease's slot"), CreaseHigh.Group(Tri), 0);
	const bool bUnder = UnderHigh.NearestAlong(At, Up, 3.0, 3.0, Height, Tri, Bary);
	TestTrue(FString::Printf(TEXT("a surface under the low reads negative (h %.4f)"), Height), bUnder && FMath::IsNearlyEqual(Height, -0.3, 1e-9));
	TestFalse(TEXT("nothing within the front and rear distances"), UnderHigh.NearestAlong(At, Up, 3.0, 0.2, Height, Tri, Bary));
	// A two-tile bake stopped once its second tile begins: false, and nothing of that tile is encoded.
	FLow Quads;
	for (int32 Tile = 0; Tile < 2; ++Tile)
	{
		const int32 B = Quads.Positions.Num();
		for (const FVector2d& C : {FVector2d(0, 0), FVector2d(1, 0), FVector2d(1, 1), FVector2d(0, 1)})
		{
			Quads.Positions.Add(FVector3d(C.X * 4.0 - 2.0 + Tile * 5.0, C.Y * 4.0 - 2.0, 0.0));
			Quads.Uvs.Add(FVector2d(C.X + Tile, C.Y));
			Quads.TangentX.Add(FVector3d(1, 0, 0));
			Quads.TangentY.Add(FVector3d(0, 1, 0));
			Quads.TangentZ.Add(FVector3d(0, 0, 1));
		}
		for (const int32 I : {0, 1, 2, 0, 2, 3}) Quads.Indices.Add(B + I);
	}
	FOptions Small;
	Small.Resolution = 32;
	Small.Front = Small.Rear = 3.0;
	Small.AoRays = 2;
	Small.AoDistance = 1.0;
	Small.Padding = 2;
	std::atomic<bool> Second(false);
	FBakeStream Stream;
	const bool bBaked = BakeStream(Quads, CreaseHigh, Small, 2, 2.0, &Second, [&Second](float, const FString& Text) { Second = Second || Text.Contains(TEXT("tile 2")); }, Stream);
	TestFalse(TEXT("a bake stopped at its second tile is not done"), bBaked);
	TestEqual(TEXT("its first tile was encoded and its second never"), Stream.Blocks[int32(EBakeMap::Normal)].Num(), 1);
	return true;
}
#endif
