// Copyright (c) 2025 EngineWire Contributors

#include "Bake/McpBakeRequest.h"

#include "Async/ParallelFor.h"
#include "McpCharLoops.h"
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

void BakeTile(const FLow& Low, const FHigh& High, const FOptions& O, int32 Tile, FTileMaps& M, const std::atomic<bool>* Stop)
{
	const int32 R = O.Resolution;
	const double Eps = 1e-4 * High.Bounds.GetSize().Size();
	auto Stopped = [Stop]() { return Stop && Stop->load(); };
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
	// Each triangle's texels, the stop flag read row by row: one triangle can span a whole tile.
	for (int32 T = 0; T < Low.NumTriangles(); ++T)
	{
		if (Stopped()) return;
		const FVector2d A = (Low.Uvs[Low.Indices[T * 3]] - FVector2d(Tile, 0)) * R, B = (Low.Uvs[Low.Indices[T * 3 + 1]] - FVector2d(Tile, 0)) * R,
						C = (Low.Uvs[Low.Indices[T * 3 + 2]] - FVector2d(Tile, 0)) * R;
		Rasterize(A, B, C, R, [&](int32 X, int32 Y, const FVector3d& W)
		{
			TexTri[Y * R + X] = T;
			TexBary[Y * R + X] = W;
		}, Stop);
	}
	if (Stopped()) return;
	// Each vertex's tangent as the engine's vertex shader rebuilds it (LocalVertexFactory.ush CalcTangentToLocal:
	// cross(cross(Z, X) w, Z) w, the tangent made orthogonal to the normal), and its handedness.
	TArray<FVector3d> VertexTangent;
	TArray<double> VertexSign;
	VertexTangent.SetNum(Low.Positions.Num());
	VertexSign.SetNum(Low.Positions.Num());
	for (int32 V = 0; V < Low.Positions.Num(); ++V)
	{
		const FVector3d& X = Low.TangentX[V];
		const FVector3d& Z = Low.TangentZ[V];
		VertexTangent[V] = X * (Z | Z) - Z * (Z | X);
		VertexSign[V] = ((Z ^ X) | Low.TangentY[V]) < 0.0 ? -1.0 : 1.0;
	}
	TArray<uint8> Hit;
	Hit.Init(0, R * R);
	// A stopped run leaves the rest of the tile unbaked: its caller drops the tile.
	ParallelFor(R * R, [&](int32 I)
	{
		const int32 T = TexTri[I];
		if (T == INDEX_NONE || Stopped()) return;
		const FVector3d W = TexBary[I];
		const int32 V0 = Low.Indices[T * 3], V1 = Low.Indices[T * 3 + 1], V2 = Low.Indices[T * 3 + 2];
		auto Mix = [&](const TArray<FVector3d>& A) { return A[V0] * W.X + A[V1] * W.Y + A[V2] * W.Z; };
		// The engine's tangent frame at the texel, as its pixel shader assembles it (MaterialTemplate.ush
		// AssembleTangentToWorld): the vertices' tangents and normals interpolated and left unnormalized, the
		// bitangent cross(N, T) times the interpolated handedness. Inside a triangle it is not orthonormal (the
		// per-pixel MikkTSpace frame), so a vector is put in it through the frame's inverse, not by dot products.
		const FVector3d P = Mix(Low.Positions), Nf = Mix(Low.TangentZ), N = Nf.GetSafeNormal();
		const FVector3d Tf = Mix(VertexTangent);
		const FVector3d Bf = (Nf ^ Tf) * (VertexSign[V0] * W.X + VertexSign[V1] * W.Y + VertexSign[V2] * W.Z);
		const FVector3d BxN = Bf ^ Nf, NxT = Nf ^ Tf, TxB = Tf ^ Bf;
		const double Det = Tf | BxN;
		auto ToTangent = [&](const FVector3d& V) { return (FVector3d(BxN | V, NxT | V, TxB | V) / Det).GetSafeNormal(); };
		// The high's surface nearest the texel along its normal line, front out and rear in. The first surface a
		// ray from the cage met could be a bump beside a crease, whose colour and normal the crease then took.
		double Height;
		int32 HitTri;
		FVector3d Bary;
		if (N.IsNearlyZero() || FMath::Abs(Det) < 1e-6 || !High.NearestAlong(P, N, O.Front, O.Rear, Height, HitTri, Bary)) return;
		Hit[I] = 1;
		const FVector3d Nh = High.Normal(HitTri, Bary);
		const FVector3d Tangent = ToTangent(Nh);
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
		const FVector3d BentTangent = ToTangent(Bent);
		Pb[0] = float(BentTangent.X), Pb[1] = float(BentTangent.Y), Pb[2] = float(BentTangent.Z);
		float* Ph = M.HitNormal.At(I % R, I / R);
		Ph[0] = float(Nh.X), Ph[1] = float(Nh.Y), Ph[2] = float(Nh.Z);
		float* Pf = M.Frame.At(I % R, I / R);
		for (int32 K = 0; K < 3; ++K) Pf[K] = float(Tf[K]), Pf[3 + K] = float(Bf[K]), Pf[6 + K] = float(Nf[K]);
	}, McpCharLoops::Flags());
	if (Stopped()) return;
	for (int32 I = 0; I < R * R; ++I)
	{
		M.Texels += TexTri[I] != INDEX_NONE ? 1 : 0;
		M.Hits += Hit[I];
		for (FBakeImage* Image : {&M.Normal, &M.Height, &M.Ao, &M.Bent, &M.Curvature, &M.Id, &M.Color, &M.HitNormal, &M.Frame})
			if (Image->W) Image->Filled[I] = Hit[I];
	}
	// Padding and filling, the stop flag read row by row (a stopped tile is dropped by its caller).
	for (FBakeImage* Image : {&M.Normal, &M.Height, &M.Ao, &M.Bent, &M.Curvature}) Dilate(*Image, O.Padding, false, Stop);
	Dilate(M.Id, O.Padding, true, Stop);
	if (M.Color.W) Dilate(M.Color, O.Padding, true, Stop);
	if (Stopped()) return;
	// The rest of the tile from the nearest baked or padded texel: the texture's smaller mips average the gutters
	// into the charts, and an empty (black) gutter darkened every chart's edge at a distance.
	const TArray<int32> Nearest = NearestFilled(M.Normal, Stop);
	for (FBakeImage* Image : {&M.Normal, &M.Height, &M.Ao, &M.Bent, &M.Curvature, &M.Id, &M.Color})
	{
		if (Stopped()) return;
		if (Image->W) FillEmpty(*Image, Nearest, Stop);
	}
}

double CurvatureRange(TArrayView<const float> Abs, const std::atomic<bool>* Stop)
{
	if (Abs.Num() == 0) return 1.0;
	// The 98th percentile by a two-pass radix selection on the floats' bits, which order as the values do (none is
	// negative): the texel of rank K found by its high 16 bits, then by its low 16 among those sharing them. Linear in
	// the texels like a selection in place, but it reorders nothing and can stop between blocks of texels.
	const int64 K = FMath::Min<int64>(Abs.Num() - 1, int64(0.98 * Abs.Num()));
	TArray<int64> Count;
	int64 Below = 0; // texels ranked before the bucket found so far
	uint32 High = 0;
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		Count.Init(0, 1 << 16);
		for (int32 I = 0; I < Abs.Num(); ++I)
		{
			if ((I & 0xFFFF) == 0 && Stop && Stop->load(std::memory_order_relaxed)) return 1.0;
			uint32 Bits = 0;
			FMemory::Memcpy(&Bits, &Abs[I], sizeof(Bits));
			if (Pass == 0) ++Count[Bits >> 16];
			else if ((Bits >> 16) == High) ++Count[Bits & 0xFFFF];
		}
		int32 Bucket = 0;
		while (Below + Count[Bucket] <= K) Below += Count[Bucket++];
		if (Pass == 0) High = uint32(Bucket);
		else
		{
			const uint32 Bits = (High << 16) | uint32(Bucket);
			float Value = 0.0f;
			FMemory::Memcpy(&Value, &Bits, sizeof(Value));
			return FMath::Max(1e-6, double(Value));
		}
	}
	return 1.0;
}
} // namespace McpBake
