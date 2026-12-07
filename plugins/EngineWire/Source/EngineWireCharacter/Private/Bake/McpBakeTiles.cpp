// Copyright (c) 2025 EngineWire Contributors

#include "Bake/McpBakeRequest.h"

#include "Async/ParallelFor.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"

namespace McpBake
{
bool ReadLow(UStaticMesh* Mesh, FLow& Out, FString& Why)
{
	const FStaticMeshRenderData* Render = Mesh ? Mesh->GetRenderData() : nullptr;
	if (!Render || Render->LODResources.Num() == 0)
	{
		Why = TEXT("the low mesh has no render data");
		return false;
	}
	const FStaticMeshLODResources& Lod = Render->LODResources[0];
	const FStaticMeshVertexBuffer& Vb = Lod.VertexBuffers.StaticMeshVertexBuffer;
	const int32 N = int32(Lod.VertexBuffers.PositionVertexBuffer.GetNumVertices());
	if (N == 0 || !Vb.GetTangentData() || !Vb.GetTexCoordData() || Vb.GetNumTexCoords() == 0)
	{
		Why = TEXT("the low mesh's render data keeps no CPU copy of its tangents and UVs");
		return false;
	}
	for (int32 V = 0; V < N; ++V)
	{
		Out.Positions.Add(FVector3d(Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(V)));
		Out.Uvs.Add(FVector2d(Vb.GetVertexUV(V, 0)));
		Out.TangentX.Add(FVector3d(Vb.VertexTangentX(V)));
		Out.TangentY.Add(FVector3d(Vb.VertexTangentY(V)));
		Out.TangentZ.Add(FVector3d(Vb.VertexTangentZ(V)));
	}
	TArray<uint32> Indices;
	Lod.IndexBuffer.GetCopy(Indices);
	for (const uint32 I : Indices) Out.Indices.Add(int32(I));
	return true;
}

namespace
{
/** An orthonormal frame with Z along N. */
void Frame(const FVector3d& N, FVector3d& X, FVector3d& Y)
{
	X = (FMath::Abs(N.X) < 0.9 ? FVector3d::XAxisVector : FVector3d::YAxisVector);
	X = (X - N * (X | N)).GetSafeNormal();
	Y = N ^ X;
}
} // namespace

TArray<FTileMaps> BakeTiles(const FLow& Low, const FHigh& High, const FOptions& O, int32 Tiles)
{
	TArray<FTileMaps> Maps;
	Maps.SetNum(Tiles);
	const int32 R = O.Resolution;
	const double Eps = 1e-4 * High.Bounds.GetSize().Size();
	for (int32 Tile = 0; Tile < Tiles; ++Tile)
	{
		FTileMaps& M = Maps[Tile];
		M.Normal.Init(R, R, 3);
		M.Height.Init(R, R, 1);
		M.Ao.Init(R, R, 1);
		M.Bent.Init(R, R, 3);
		M.Curvature.Init(R, R, 1);
		M.Id.Init(R, R, 3);
		if (O.SlotColors.Num()) M.Color.Init(R, R, 3);
		M.HitNormal.Init(R, R, 3);
		M.Frame.Init(R, R, 9);
		// Which low triangle and where each texel centre falls (texel row y at v = (y + 0.5) / R, the engine's top-down V).
		TArray<int32> TexTri;
		TArray<FVector3d> TexBary;
		TexTri.Init(INDEX_NONE, R * R);
		TexBary.SetNumZeroed(R * R);
		for (int32 T = 0; T < Low.NumTriangles(); ++T)
		{
			const FVector2d A = (Low.Uvs[Low.Indices[T * 3]] - FVector2d(Tile, 0)) * R, B = (Low.Uvs[Low.Indices[T * 3 + 1]] - FVector2d(Tile, 0)) * R,
							C = (Low.Uvs[Low.Indices[T * 3 + 2]] - FVector2d(Tile, 0)) * R;
			Rasterize(A, B, C, R, [&](int32 X, int32 Y, const FVector3d& W)
			{
				TexTri[Y * R + X] = T;
				TexBary[Y * R + X] = W;
			});
		}
		TArray<uint8> Hit;
		Hit.Init(0, R * R);
		ParallelFor(R * R, [&](int32 I)
		{
			const int32 T = TexTri[I];
			if (T == INDEX_NONE) return;
			const FVector3d W = TexBary[I];
			const int32 V0 = Low.Indices[T * 3], V1 = Low.Indices[T * 3 + 1], V2 = Low.Indices[T * 3 + 2];
			auto Mix = [&](const TArray<FVector3d>& A) { return A[V0] * W.X + A[V1] * W.Y + A[V2] * W.Z; };
			const FVector3d P = Mix(Low.Positions), N = Mix(Low.TangentZ).GetSafeNormal();
			// The engine's frame at the texel: the interpolated normal, the tangent made orthogonal to it, the
			// bitangent's handedness from the interpolated one.
			const FVector3d Tx = (Mix(Low.TangentX) - N * (Mix(Low.TangentX) | N)).GetSafeNormal();
			const FVector3d By = (N ^ Tx) * (((N ^ Tx) | Mix(Low.TangentY)) < 0.0 ? -1.0 : 1.0);
			// The high's surface nearest the texel along its normal line, front out and rear in. The first surface a
			// ray from the cage met could be a bump beside a crease, whose colour and normal the crease then took.
			double Height;
			int32 HitTri;
			FVector3d Bary;
			if (N.IsNearlyZero() || !High.NearestAlong(P, N, O.Front, O.Rear, Height, HitTri, Bary)) return;
			Hit[I] = 1;
			const FVector3d Nh = High.Normal(HitTri, Bary);
			const FVector3d Tangent(Nh | Tx, Nh | By, Nh | N);
			float* Px = M.Normal.At(I % R, I / R);
			Px[0] = float(Tangent.X), Px[1] = float(Tangent.Y), Px[2] = float(Tangent.Z);
			*M.Height.At(I % R, I / R) = float(Height);
			*M.Curvature.At(I % R, I / R) = float(High.Curvature(HitTri, Bary));
			const FLinearColor Id = IdColor(High.Group(HitTri));
			float* Pi = M.Id.At(I % R, I / R);
			Pi[0] = Id.R, Pi[1] = Id.G, Pi[2] = Id.B;
			if (M.Color.W)
			{
				const FLinearColor& Slot = O.SlotColors[FMath::Clamp(High.Group(HitTri), 0, O.SlotColors.Num() - 1)];
				float* Pc = M.Color.At(I % R, I / R);
				Pc[0] = Slot.R, Pc[1] = Slot.G, Pc[2] = Slot.B;
			}
			// Ambient occlusion and the bent normal: cosine-weighted rays over the high's hemisphere, the strata turned per texel.
			FVector3d Hx, Hy, Open = FVector3d::ZeroVector;
			Frame(Nh, Hx, Hy);
			const FVector3d From = High.Point(HitTri, Bary) + Nh * Eps;
			int32 Blocked = 0;
			const double Turn = 2.0 * PI * FMath::Frac(double(uint32(I) * 2654435761u) / 4294967296.0);
			for (int32 Ray = 0; Ray < O.AoRays; ++Ray)
			{
				const FVector3d L = CosineDirection(Ray, O.AoRays, Turn);
				const FVector3d D = (Hx * L.X + Hy * L.Y + Nh * L.Z).GetSafeNormal();
				double Ta;
				int32 Ia;
				FVector3d Ba;
				if (High.Hit(From, D, O.AoDistance, Ta, Ia, Ba)) ++Blocked;
				else Open += D;
			}
			*M.Ao.At(I % R, I / R) = O.AoRays > 0 ? 1.0f - float(Blocked) / O.AoRays : 1.0f;
			const FVector3d Bent = Open.IsNearlyZero() ? Nh : Open.GetSafeNormal();
			float* Pb = M.Bent.At(I % R, I / R);
			Pb[0] = float(Bent | Tx), Pb[1] = float(Bent | By), Pb[2] = float(Bent | N);
			float* Ph = M.HitNormal.At(I % R, I / R);
			Ph[0] = float(Nh.X), Ph[1] = float(Nh.Y), Ph[2] = float(Nh.Z);
			float* Pf = M.Frame.At(I % R, I / R);
			for (int32 K = 0; K < 3; ++K) Pf[K] = float(Tx[K]), Pf[3 + K] = float(By[K]), Pf[6 + K] = float(N[K]);
		});
		for (int32 I = 0; I < R * R; ++I)
		{
			M.Texels += TexTri[I] != INDEX_NONE ? 1 : 0;
			M.Hits += Hit[I];
			for (FBakeImage* Image : {&M.Normal, &M.Height, &M.Ao, &M.Bent, &M.Curvature, &M.Id, &M.Color, &M.HitNormal, &M.Frame})
				if (Image->W) Image->Filled[I] = Hit[I];
		}
		for (FBakeImage* Image : {&M.Normal, &M.Height, &M.Ao, &M.Bent, &M.Curvature}) Dilate(*Image, O.Padding, false);
		Dilate(M.Id, O.Padding, true);
		if (M.Color.W) Dilate(M.Color, O.Padding, true);
		// The rest of the tile from the nearest baked or padded texel: the texture's smaller mips average the gutters
		// into the charts, and an empty (black) gutter darkened every chart's edge at a distance.
		const TArray<int32> Nearest = NearestFilled(M.Normal);
		for (FBakeImage* Image : {&M.Normal, &M.Height, &M.Ao, &M.Bent, &M.Curvature, &M.Id, &M.Color})
			if (Image->W) FillEmpty(*Image, Nearest);
	}
	return Maps;
}

double CurvatureRange(const TArray<FTileMaps>& Maps)
{
	TArray<float> Abs;
	for (const FTileMaps& M : Maps)
		for (int32 I = 0; I < M.Curvature.Data.Num(); ++I)
			if (M.HitNormal.Filled[I]) Abs.Add(FMath::Abs(M.Curvature.Data[I]));
	if (Abs.Num() == 0) return 1.0;
	Abs.Sort();
	return FMath::Max(1e-6, double(Abs[FMath::Min(Abs.Num() - 1, int32(0.98 * Abs.Num()))]));
}
} // namespace McpBake
