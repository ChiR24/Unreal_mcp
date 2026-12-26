// Copyright (c) 2025 EngineWire Contributors

#include "Sculpt/McpSculpt.h"

#include "Async/ParallelFor.h"
#include "McpCharLoops.h"

namespace McpSculpt
{
void FGrid::Init(const FBox3d& Box, double InVoxel, int32 Pad, float Value)
{
	Voxel = InVoxel;
	Origin = Box.Min - FVector3d(Pad * Voxel);
	Dims = DimsFor(Box, Voxel, Pad);
	Phi.Init(Value, int64(Dims.X) * Dims.Y * Dims.Z);
}

FIntVector FGrid::DimsFor(const FBox3d& Box, double Voxel, int32 Pad)
{
	const FVector3d Size = Box.GetSize();
	return FIntVector(FMath::CeilToInt32(Size.X / Voxel) + 2 * Pad + 1, FMath::CeilToInt32(Size.Y / Voxel) + 2 * Pad + 1, FMath::CeilToInt32(Size.Z / Voxel) + 2 * Pad + 1);
}

double FGrid::Sample(const FVector3d& P) const
{
	const FVector3d G = (P - Origin) / Voxel;
	const int32 I = FMath::Clamp(FMath::FloorToInt32(G.X), 0, Dims.X - 2);
	const int32 J = FMath::Clamp(FMath::FloorToInt32(G.Y), 0, Dims.Y - 2);
	const int32 K = FMath::Clamp(FMath::FloorToInt32(G.Z), 0, Dims.Z - 2);
	const double X = FMath::Clamp(G.X - I, 0.0, 1.0), Y = FMath::Clamp(G.Y - J, 0.0, 1.0), Z = FMath::Clamp(G.Z - K, 0.0, 1.0);
	auto At = [&](int32 A, int32 B, int32 C) { return double(Phi[Index(I + A, J + B, K + C)]); };
	const double X00 = FMath::Lerp(At(0, 0, 0), At(1, 0, 0), X), X10 = FMath::Lerp(At(0, 1, 0), At(1, 1, 0), X);
	const double X01 = FMath::Lerp(At(0, 0, 1), At(1, 0, 1), X), X11 = FMath::Lerp(At(0, 1, 1), At(1, 1, 1), X);
	return FMath::Lerp(FMath::Lerp(X00, X10, Y), FMath::Lerp(X01, X11, Y), Z);
}

double SmoothMin(double A, double B, double K)
{
	if (K <= 0.0) return FMath::Min(A, B);
	const double H = FMath::Max(K - FMath::Abs(A - B), 0.0) / K;
	return FMath::Min(A, B) - H * H * K * 0.25;
}

namespace
{
/** The chain's nearest place to P by its signed distance: the distance to the axis there and the radius there. */
void Nearest(const FStroke& Stroke, const FVector3d& P, double& OutAxis, double& OutRadius)
{
	OutAxis = (P - Stroke.Points[0]).Size();
	OutRadius = Stroke.Radii[0];
	for (int32 S = 0; S + 1 < Stroke.Points.Num(); ++S)
	{
		const FVector3d A = Stroke.Points[S], D = Stroke.Points[S + 1] - A;
		const double Len2 = D.SizeSquared();
		const double T = Len2 > 0.0 ? FMath::Clamp(((P - A) | D) / Len2, 0.0, 1.0) : 0.0;
		const double Axis = (P - (A + D * T)).Size(), Radius = FMath::Lerp(Stroke.Radii[S], Stroke.Radii[S + 1], T);
		if (Axis - Radius < OutAxis - OutRadius)
		{
			OutAxis = Axis;
			OutRadius = Radius;
		}
	}
}
} // namespace

double FStroke::Distance(const FVector3d& P) const
{
	if (Form != EForm::Chain)
	{
		const FVector3d Own = Turn.UnrotateVector(P - Points[0]);
		if (Form == EForm::Box)
		{
			const FVector3d Past = Own.GetAbs() - Half + FVector3d(Round);
			return Past.ComponentMax(FVector3d::ZeroVector).Size() + FMath::Min(Past.GetMax(), 0.0) - Round;
		}
		const double Near = (Own / Half).Size(), Slope = (Own / (Half * Half)).Size();
		return Slope > 1e-12 ? Near * (Near - 1.0) / Slope : -Half.GetMin();
	}
	double Axis, Radius;
	Nearest(*this, P, Axis, Radius);
	return Axis - Radius;
}

FBox3d FStroke::Bounds() const
{
	FBox3d Box(ForceInit);
	if (Form != EForm::Chain)
	{
		const FVector3d Reach = Turn.RotateVector(FVector3d(Half.X, 0.0, 0.0)).GetAbs() + Turn.RotateVector(FVector3d(0.0, Half.Y, 0.0)).GetAbs() + Turn.RotateVector(FVector3d(0.0, 0.0, Half.Z)).GetAbs() + FVector3d(Blend);
		return FBox3d(Points[0] - Reach, Points[0] + Reach);
	}
	for (int32 I = 0; I < Points.Num(); ++I)
	{
		const double R = Radii[I] + Blend + FMath::Max(Amount, 0.0);
		Box += Points[I] - FVector3d(R);
		Box += Points[I] + FVector3d(R);
	}
	return Box;
}

int64 Solidify(const McpSpatial::FMesh& Source, double Band, FGrid& Grid, const std::atomic<bool>* Stop)
{
	auto Stopped = [Stop]() { return Stop && Stop->load(std::memory_order_relaxed); };
	if (Stopped()) return 0;
	McpSpatial::FWindingNumber Tree;
	Tree.Build(Source.Positions, Source.Indices, 2.0, 2, Stop);
	// The grid's nodes in batches of whole slabs, each queried, signed and let go before the next: a cancel ends the pass
	// at the next batch, and the nodes and winding numbers held never pass one batch.
	const int64 Slab = int64(Grid.Dims.X) * Grid.Dims.Y;
	const int32 SlabsPerBatch = int32(FMath::Clamp<int64>(SolidifyBatchNodes / FMath::Max<int64>(Slab, 1), 1, FMath::Max(Grid.Dims.Z, 1)));
	TArray<FVector3d> Nodes;
	TArray<double> Winding;
	int64 Inside = 0;
	for (int32 K0 = 0; K0 < Grid.Dims.Z; K0 += SlabsPerBatch)
	{
		if (Stopped()) return Inside;
		const int32 K1 = FMath::Min(K0 + SlabsPerBatch, Grid.Dims.Z);
		const int64 First = Grid.Index(0, 0, K0);
		Nodes.SetNumUninitialized(int32(Slab * (K1 - K0)));
		for (int32 K = K0; K < K1; ++K)
			for (int32 J = 0; J < Grid.Dims.Y; ++J)
				for (int32 I = 0; I < Grid.Dims.X; ++I) Nodes[int32(Grid.Index(I, J, K) - First)] = Grid.Node(I, J, K);
		Winding.SetNumUninitialized(Nodes.Num());
		Tree.QueryMany(Nodes, Winding);
		if (Stopped()) return Inside;
		ParallelFor(Nodes.Num(), [&](int32 N)
		{
			if (Stopped()) return;
			int32 Tri = INDEX_NONE;
			FVector3d Bary;
			double D = Tree.NearestDistance(Nodes[N], Tri, Bary, Band);
			if (Tri == INDEX_NONE || D > Band) D = Band;
			Grid.Phi[First + N] = float(Winding[N] >= 0.5 ? -D : D);
		}, McpCharLoops::Flags());
		for (const double W : Winding) Inside += W >= 0.5 ? 1 : 0;
	}
	return Inside;
}

void ApplyStroke(const FStroke& Stroke, double Band, FGrid& Grid, const std::atomic<bool>* Stop)
{
	const FBox3d Box = Stroke.Bounds().ExpandBy(Band);
	const FIntVector Lo(FMath::Max(0, FMath::FloorToInt32((Box.Min.X - Grid.Origin.X) / Grid.Voxel)), FMath::Max(0, FMath::FloorToInt32((Box.Min.Y - Grid.Origin.Y) / Grid.Voxel)),
		FMath::Max(0, FMath::FloorToInt32((Box.Min.Z - Grid.Origin.Z) / Grid.Voxel)));
	const FIntVector Hi(FMath::Min(Grid.Dims.X - 1, FMath::CeilToInt32((Box.Max.X - Grid.Origin.X) / Grid.Voxel)), FMath::Min(Grid.Dims.Y - 1, FMath::CeilToInt32((Box.Max.Y - Grid.Origin.Y) / Grid.Voxel)),
		FMath::Min(Grid.Dims.Z - 1, FMath::CeilToInt32((Box.Max.Z - Grid.Origin.Z) / Grid.Voxel)));
	if (Hi.Z < Lo.Z) return;
	ParallelFor(Hi.Z - Lo.Z + 1, [&](int32 Slab)
	{
		const int32 K = Lo.Z + Slab;
		for (int32 J = Lo.Y; J <= Hi.Y; ++J)
		{
			if (Stop && Stop->load(std::memory_order_relaxed)) return;
			for (int32 I = Lo.X; I <= Hi.X; ++I)
			{
				float& Phi = Grid.Phi[Grid.Index(I, J, K)];
				const double S = Stroke.Distance(Grid.Node(I, J, K));
				double V = Phi;
				if (Stroke.Op == FStroke::EOp::Add) V = SmoothMin(V, S, Stroke.Blend);
				else if (Stroke.Op == FStroke::EOp::Carve) V = -SmoothMin(-V, S, Stroke.Blend);
				else
				{
					// The falloff (1 - x^2)^2, x the distance from the chain's axis over its radius there.
					double Axis, Radius;
					Nearest(Stroke, Grid.Node(I, J, K), Axis, Radius);
					const double X = Radius > 0.0 ? Axis / Radius : 1.0;
					if (X < 1.0) V -= Stroke.Amount * FMath::Square(1.0 - X * X);
				}
				Phi = float(FMath::Clamp(V, -Band, Band));
			}
		}
	}, McpCharLoops::Flags());
}
} // namespace McpSculpt
