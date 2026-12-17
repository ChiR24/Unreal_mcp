// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpAutoRig.h"

namespace McpAutoRig
{
namespace
{
// How far a cross-section is from round: its RMS radius over a disk's of the same area (sqrt(2) RMS / sqrt(A / pi)):
// 1 for a disk, 1.02 for a square, 1.12 for a 2:1 ellipse, 1.29 for 3:1. The area counts the cells' footprints on
// the section's plane once each (the slab is about one and a half cells thick).
double SectionRoundness(const FSolidGrid& Grid, const TArray<int32>& Cells, const FVector3d& Centre, const FVector3d& Normal)
{
	if (Cells.Num() == 0) return 0.0;
	const FVector3d U = (FMath::Abs(Normal.Z) < 0.9 ? Normal ^ FVector3d::ZAxisVector : Normal ^ FVector3d::XAxisVector).GetSafeNormal();
	const FVector3d V = (Normal ^ U).GetSafeNormal();
	TSet<FIntPoint> Footprint;
	double Spread = 0.0;
	for (int32 C : Cells)
	{
		const FVector3d P = Grid.Center(Grid.Cells[C]) - Centre;
		const double A = P | U, B = P | V;
		Spread += A * A + B * B;
		Footprint.Add(FIntPoint(FMath::RoundToInt(A / Grid.H), FMath::RoundToInt(B / Grid.H)));
	}
	const double Rms = FMath::Sqrt(Spread / Cells.Num());
	const double Equal = FMath::Sqrt(Footprint.Num() * Grid.H * Grid.H / PI);
	return Equal > 0.0 ? FMath::Sqrt(2.0) * Rms / Equal : 0.0;
}
} // namespace

bool FitSkeleton(const FSurface& Surface, const FSkeleton& Skeleton, const FFitOptions& Options, FFitResult& Out, FString& OutError)
{
	McpSpatial::FWindingNumber Winding;
	Winding.Build(Surface.Positions, Surface.Triangles);
	FSolidGrid Grid;
	if (!BuildSolidGrid(Surface, Winding, Options.Resolution, Grid, OutError)) return false;
	TArray<double> Dist;
	DistanceToOutside(Grid, Dist);
	const int32 NB = Skeleton.Bones.Num();
	Out.Joints.SetNum(NB);
	Out.Moved.Init(0.0, NB);
	Out.Radius.Init(0.0, NB);
	Out.bFitted.Init(false, NB);
	Out.bJunction.Init(false, NB);
	Out.Section.Init(FVector3d::ZeroVector, NB);
	Out.Cells = Grid.Cells.Num();
	// The most each joint may move: the cap it was fitted under, a mirror partner's for a joint moved only by symmetry.
	TArray<double> CapOf;
	CapOf.Init(0.0, NB);
	TArray<FVector3d> Joints;
	for (int32 I = 0; I < NB; ++I) Joints.Add(Skeleton.Bones[I].Component.GetLocation());
	Out.Joints = Joints;
	TArray<double> JointW;
	JointW.SetNumZeroed(NB);
	Winding.QueryMany(Joints, JointW);
	TArray<int32> Subtree;
	Subtree.Init(1, NB);
	for (int32 I = NB - 1; I >= 0; --I)
	{
		const int32 P = Skeleton.Bones[I].Parent;
		if (P >= 0 && P < I) Subtree[P] += Subtree[I];
	}
	for (int32 I = 0; I < NB; ++I)
	{
		const FBone& B = Skeleton.Bones[I];
		if (FMath::Abs(JointW[I]) < 0.5) continue; // outside the solid (a root on the floor, an IK target): left alone
		if (Options.Only.Num() && !Options.Only.Contains(B.Name)) continue;
		// The bone's direction here: in from its parent (when the parent is a deform bone inside the solid, not a root
		// on the floor) and out to its main child (the child carrying the most bones: at the pelvis the spine, not the
		// legs and tail that also start there) where that carries on the same way, within 60 degrees (at the head the
		// ears and jaw do not).
		int32 Main = INDEX_NONE;
		for (int32 C : Skeleton.Children(I))
		{
			if (Main == INDEX_NONE || Subtree[C] > Subtree[Main]) Main = C;
		}
		const FVector3d In = B.Parent >= 0 && FMath::Abs(JointW[B.Parent]) >= 0.5 ? (Joints[I] - Joints[B.Parent]).GetSafeNormal() : FVector3d::ZeroVector;
		const FVector3d OutDir = Main != INDEX_NONE ? (Joints[Main] - Joints[I]).GetSafeNormal() : FVector3d::ZeroVector;
		FVector3d Dir = In;
		if (!OutDir.IsNearlyZero() && (In.IsNearlyZero() || (In | OutDir) > 0.5)) Dir += OutDir;
		Dir = Dir.GetSafeNormal();
		if (Dir.IsNearlyZero()) continue;
		// The cell holding a point (or the nearest inside one), then its cross-section: the slab one cell thick across
		// the bone, flooded from there through joined cells within a reach of the point.
		double Reach = 0.0;
		for (int32 C : Skeleton.Children(I)) Reach = FMath::Max(Reach, FVector3d::Dist(Joints[C], Joints[I]));
		if (B.Parent >= 0) Reach = FMath::Max(Reach, FVector3d::Dist(Joints[B.Parent], Joints[I]));
		Reach = FMath::Max(Reach, 4.0 * Grid.H);
		const auto Section = [&Grid](const FVector3d& At, const FVector3d& Across, double Within)
		{
			TArray<int32> Out;
			const FVector3d F = (At - Grid.Origin) / Grid.H;
			const FIntVector C0(FMath::RoundToInt(F.X), FMath::RoundToInt(F.Y), FMath::RoundToInt(F.Z));
			int32 Seed = Grid.UnknownAt(C0);
			for (int32 R = 1; Seed == INDEX_NONE && R <= 2; ++R)
			{
				double BestD = 1e300;
				for (int32 Z = -R; Z <= R; ++Z)
					for (int32 Y = -R; Y <= R; ++Y)
						for (int32 X = -R; X <= R; ++X)
						{
							const int32 U = Grid.UnknownAt(C0 + FIntVector(X, Y, Z));
							if (U == INDEX_NONE) continue;
							const double D = FVector3d::DistSquared(Grid.Center(Grid.Cells[U]), At);
							if (D < BestD)
							{
								BestD = D;
								Seed = U;
							}
						}
			}
			if (Seed == INDEX_NONE) return Out;
			Out.Add(Seed);
			TSet<int32> Seen{Seed};
			for (int32 K = 0; K < Out.Num(); ++K)
			{
				for (int32 N : Grid.Neighbours[Out[K]])
				{
					if (Seen.Contains(N)) continue;
					Seen.Add(N);
					const FVector3d P = Grid.Center(Grid.Cells[N]) - At;
					if (FMath::Abs(P | Across) > 0.75 * Grid.H || P.Size() > Within) continue;
					Out.Add(N);
				}
			}
			return Out;
		};
		const TArray<int32> Slab = Section(Joints[I], Dir, Reach);
		if (Slab.Num() == 0) continue;
		double MaxD = 0.0;
		for (int32 U : Slab) MaxD = FMath::Max(MaxD, Dist[U]);
		// The centre of the cross-section: for a limb (a tube), where the medial axis crosses it. Its plain centroid,
		// not the distance ridge, which near a limb's end bends off to the corners where the end meets the sides.
		FVector3d Sum = FVector3d::ZeroVector;
		for (int32 U : Slab) Sum += Grid.Center(Grid.Cells[U]);
		FVector3d Target = Sum / Slab.Num();
		// A junction (a hip or shoulder where the limb meets the trunk): cut across the limb there, the section is a
		// slice of the trunk, far wider than the limb's own section halfway down the bone, or far wider than round.
		const double Roundness = SectionRoundness(Grid, Slab, Target, Dir);
		bool bJunction = Roundness > Options.MaxSectionRatio;
		Out.Section[I].X = Roundness;
		Out.Section[I].Y = MaxD;
		// The limb's own section: halfway to the farthest child (the next joint down the limb, past twist bones).
		int32 Far = INDEX_NONE;
		for (int32 C : Skeleton.Children(I))
		{
			if (Far == INDEX_NONE || FVector3d::DistSquared(Joints[C], Joints[I]) > FVector3d::DistSquared(Joints[Far], Joints[I])) Far = C;
		}
		for (int32 C : TArray<int32>{Far})
		{
			if (C == INDEX_NONE) continue;
			const FVector3d Down = (Joints[C] - Joints[I]).GetSafeNormal();
			if (Down.IsNearlyZero()) continue;
			const FVector3d Mid = 0.5 * (Joints[I] + Joints[C]);
			if (FMath::Abs(Winding.Query(Mid)) < 0.5) continue;
			const TArray<int32> Limb = Section(Mid, Down, Reach);
			// Areas: a section over MaxSectionRatio squared times the limb's is not the limb's.
			if (Limb.Num() > 0 && Slab.Num() > FMath::Square(Options.MaxSectionRatio) * Limb.Num()) bJunction = true;
			Out.Section[I].Z = Limb.Num() > 0 ? double(Slab.Num()) / Limb.Num() : 0.0;
		}
		if (bJunction)
		{
			// The limb's own medial axis, extended into the trunk: the line through the centres of its sections a third
			// and two thirds of the way down. The joint moves across onto it (a hip onto the thigh's axis); a junction
			// with no limb under it (the pelvis, the head) stays.
			Out.bJunction[I] = true;
			if (Far == INDEX_NONE) continue;
			// A branch (the pelvis, the chest: more than one child far down) has no one limb under it.
			int32 FarKids = 0;
			for (int32 C : Skeleton.Children(I)) FarKids += FVector3d::Dist(Joints[C], Joints[I]) > 0.5 * FVector3d::Dist(Joints[Far], Joints[I]);
			if (FarKids > 1) continue;
			const FVector3d Down = (Joints[Far] - Joints[I]).GetSafeNormal();
			FVector3d Centre[2];
			bool bLine = !Down.IsNearlyZero();
			for (int32 K = 0; K < 2 && bLine; ++K)
			{
				const FVector3d At = Joints[I] + (K == 0 ? 1.0 / 3.0 : 2.0 / 3.0) * (Joints[Far] - Joints[I]);
				const TArray<int32> Limb = FMath::Abs(Winding.Query(At)) >= 0.5 ? Section(At, Down, Reach) : TArray<int32>();
				if (Limb.Num() == 0)
				{
					bLine = false;
					break;
				}
				FVector3d C = FVector3d::ZeroVector;
				for (int32 U : Limb) C += Grid.Center(Grid.Cells[U]);
				Centre[K] = C / Limb.Num();
				// Only a limb that is a limb there (round): a bone running inside the trunk (a dog's humerus, held
				// against the chest) has no tube of its own to give an axis.
				if (SectionRoundness(Grid, Limb, Centre[K], Down) > Options.MaxSectionRatio) bLine = false;
			}
			const FVector3d Axis = bLine ? (Centre[1] - Centre[0]).GetSafeNormal() : FVector3d::ZeroVector;
			if (Axis.IsNearlyZero()) continue;
			Target = Centre[0] + ((Joints[I] - Centre[0]) | Axis) * Axis;
		}
		// Only across the bone: the joint keeps its place along it.
		Target -= ((Target - Joints[I]) | Dir) * Dir;
		FVector3d Move = Target - Joints[I];
		const double Cap = Options.MaxMove >= 0.0 ? Options.MaxMove : MaxD;
		if (Move.Size() > Cap) Move = Move.GetSafeNormal() * Cap;
		Out.Joints[I] = Joints[I] + Move;
		CapOf[I] = Cap;
		Out.Radius[I] = MaxD;
		Out.bFitted[I] = true;
	}
	// Mirror pairs are placed whole, as exact images within both caps; the cap of every other joint holds for its own
	// final move.
	TArray<bool> bPaired;
	bPaired.Init(false, NB);
	if (Options.bSymmetric)
	{
		const FMirror Mirror = FindMirror(Surface, Skeleton);
		if (Mirror.Axis != INDEX_NONE)
		{
			// With bones named, a pair is mirrored only when both sides are named: an unnamed side is never moved.
			const auto Listed = [&Options, &Skeleton](int32 Bone) { return Options.Only.Num() == 0 || Options.Only.Contains(Skeleton.Bones[Bone].Name); };
			const double Eps = 1e-9 * FMath::Max(1.0, Grid.H);
			TArray<FVector3d> Sym = Out.Joints;
			for (int32 I = 0; I < NB; ++I)
			{
				const int32 M = Mirror.Bone[I];
				if (M == INDEX_NONE || M < I || !Listed(I) || !Listed(M) || (!Out.bFitted[I] && !Out.bFitted[M])) continue;
				if (!Out.bFitted[I]) CapOf[I] = CapOf[M];
				if (!Out.bFitted[M]) CapOf[M] = CapOf[I];
				bPaired[I] = bPaired[M] = true;
				if (PlaceMirrorPair(Mirror, I, M, Joints, CapOf, Out.Joints, Eps, Sym)) continue;
				// Defined for a pair no placement mirrors within both caps: both stay where they were, and are named.
				Sym[I] = Joints[I];
				Sym[M] = Joints[M];
				Out.Unmirrored.Add(I);
				if (M != I) Out.Unmirrored.Add(M);
			}
			Out.Joints = Sym;
		}
	}
	for (int32 I = 0; I < NB; ++I)
	{
		const FVector3d Move = Out.Joints[I] - Joints[I];
		if (!bPaired[I] && Move.Size() > CapOf[I]) Out.Joints[I] = Joints[I] + Move.GetSafeNormal() * CapOf[I];
		Out.Moved[I] = FVector3d::Dist(Out.Joints[I], Joints[I]);
	}
	return true;
}
} // namespace McpAutoRig
