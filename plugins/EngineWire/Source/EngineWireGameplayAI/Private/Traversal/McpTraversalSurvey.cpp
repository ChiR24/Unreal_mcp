// Copyright (c) 2025 EngineWire Contributors
//
// The level as floors and platforms. Each cell's centre is traced straight down against complex collision, every
// surface it meets in turn (a complex trace passes out of a solid, so floors under floors are found too); a hit is a
// floor when its slope is walkable and the capsule, a few centimetres over it, overlaps nothing. Neighbouring floors
// join when one is within a step (plus what a walkable slope climbs across a cell) of the other and a ball swept
// between them a step up meets no wall; the joined floors are platforms.

#include "Traversal/McpTraversal.h"

#include "Engine/World.h"

namespace McpTraversal
{
namespace
{
int32 Root(TArray<int32>& Parent, int32 At)
{
	while (Parent[At] != At)
	{
		Parent[At] = Parent[Parent[At]];
		At = Parent[At];
	}
	return At;
}
} // namespace

FString FPlatform::Name() const
{
	return Actor ? Actor->GetActorLabel() : FString::Printf(TEXT("floor at (%.0f, %.0f, %.0f)"), Box.GetCenter().X, Box.GetCenter().Y, Box.Max.Z);
}

int32 FSurvey::CellOf(const FVector& Point) const
{
	const int32 X = FMath::FloorToInt((Point.X - Area.Min.X) / CellCm), Y = FMath::FloorToInt((Point.Y - Area.Min.Y) / CellCm);
	return X >= 0 && Y >= 0 && X < Width && Y < Height ? Y * Width + X : INDEX_NONE;
}

int32 FSurvey::FloorNear(const FVector& Feet, double Cm) const
{
	const int32 Reach = FMath::CeilToInt(Cm / CellCm);
	const int32 Cx = FMath::FloorToInt((Feet.X - Area.Min.X) / CellCm), Cy = FMath::FloorToInt((Feet.Y - Area.Min.Y) / CellCm);
	int32 Best = INDEX_NONE;
	double BestCm = TNumericLimits<double>::Max();
	for (int32 Y = FMath::Max(Cy - Reach, 0); Y <= FMath::Min(Cy + Reach, Height - 1); ++Y)
	{
		for (int32 X = FMath::Max(Cx - Reach, 0); X <= FMath::Min(Cx + Reach, Width - 1); ++X)
		{
			for (const int32 F : ByCell[Y * Width + X])
			{
				const FVector& At = Floors[F].At;
				const double Cost = FVector::Dist(At, Feet);
				if (At.Z <= Feet.Z + Moves.StepCm && At.Z >= Feet.Z - 2.0 * Moves.HalfHeightCm - Moves.StepCm && FVector::Dist2D(At, Feet) <= Cm && Cost < BestCm)
				{
					Best = F;
					BestCm = Cost;
				}
			}
		}
	}
	return Best;
}

int32 FSurvey::FloorOn(const AActor* Actor) const
{
	const FBox Box = Actor->GetComponentsBoundingBox(false, true);
	const FVector Top(Box.GetCenter().X, Box.GetCenter().Y, Box.Max.Z);
	int32 Best = INDEX_NONE;
	double BestCm = TNumericLimits<double>::Max();
	for (int32 F = 0; F < Floors.Num(); ++F)
	{
		const double Cost = FVector::Dist(Floors[F].At, Top);
		if (Floors[F].Actor == Actor && Cost < BestCm)
		{
			Best = F;
			BestCm = Cost;
		}
	}
	return Best != INDEX_NONE ? Best : FloorNear(Top + FVector(0.0, 0.0, Moves.StepCm), FMath::Max(Box.GetExtent().X, Box.GetExtent().Y) + CellCm);
}

bool Survey(UWorld* World, const FMoves& Moves, const FBox& Area, double CellCm, FSurvey& Out, FString& Error, int32 MaxCells)
{
	Out = FSurvey();
	Out.Moves = Moves;
	Out.Area = Area;
	const FVector Size = Area.GetSize();
	if (!Area.IsValid || Size.X <= 0.0 || Size.Y <= 0.0)
	{
		Error = TEXT("The area to survey is empty.");
		return false;
	}
	// Coarser cells when the area holds too many.
	Out.CellCm = FMath::Max(CellCm, FMath::Sqrt(Size.X * Size.Y / MaxCells));
	Out.Width = FMath::Max(1, FMath::CeilToInt(Size.X / Out.CellCm));
	Out.Height = FMath::Max(1, FMath::CeilToInt(Size.Y / Out.CellCm));
	Out.ByCell.SetNum(Out.Width * Out.Height);
	FCollisionQueryParams Complex = QueryParams(World);
	Complex.bTraceComplex = true;
	const FCollisionQueryParams Simple = QueryParams(World);
	const FCollisionShape Body = FCollisionShape::MakeCapsule(FMath::Max(Moves.RadiusCm - 1.0, 1.0), FMath::Max(Moves.HalfHeightCm - 1.0, 1.0));
	Out.Deadline = FPlatformTime::Seconds() + SurveySeconds;
	for (int32 Cell = 0; Cell < Out.ByCell.Num(); ++Cell)
	{
		if (Cell % 1024 == 0 && FPlatformTime::Seconds() > Out.Deadline)
		{
			Error = FString::Printf(TEXT("The survey passed %.0f s at cell %d of %d: narrow marginCm or raise cellCm."), SurveySeconds, Cell, Out.ByCell.Num());
			return false;
		}
		const double X = Area.Min.X + (Cell % Out.Width + 0.5) * Out.CellCm, Y = Area.Min.Y + (Cell / Out.Width + 0.5) * Out.CellCm;
		FVector Start(X, Y, Area.Max.Z + 1.0);
		const FVector End(X, Y, Area.Min.Z - 1.0);
		for (int32 Layer = 0; Layer < 16; ++Layer)
		{
			FHitResult Hit;
			if (!World->LineTraceSingleByChannel(Hit, Start, End, ECC_Pawn, Complex))
			{
				break;
			}
			if (Hit.ImpactNormal.Z >= Moves.WalkableZ &&
				!World->OverlapBlockingTestByChannel(Hit.ImpactPoint + FVector(0.0, 0.0, Moves.HalfHeightCm + 3.0), FQuat::Identity, ECC_Pawn, Body, Simple))
			{
				FFloor Floor;
				Floor.At = Hit.ImpactPoint;
				Floor.Cell = Cell;
				Floor.Actor = Hit.GetActor();
				Out.ByCell[Cell].Add(Out.Floors.Add(Floor));
			}
			Start = FVector(X, Y, Hit.ImpactPoint.Z - 1.0);
			if (Start.Z <= End.Z)
			{
				break;
			}
		}
	}
	// Join neighbours.
	TArray<int32> Parent;
	Parent.SetNum(Out.Floors.Num());
	for (int32 F = 0; F < Parent.Num(); ++F)
	{
		Parent[F] = F;
	}
	const double Climb = Moves.StepCm + Out.CellCm * FMath::Sqrt(FMath::Max(1.0 - Moves.WalkableZ * Moves.WalkableZ, 0.0)) / FMath::Max(Moves.WalkableZ, 0.05);
	const double Ball = FMath::Min(Moves.RadiusCm * 0.5, Out.CellCm * 0.4);
	for (int32 Cell = 0; Cell < Out.ByCell.Num(); ++Cell)
	{
		const int32 X = Cell % Out.Width, Y = Cell / Out.Width;
		const int32 Next[2] = {X + 1 < Out.Width ? Cell + 1 : INDEX_NONE, Y + 1 < Out.Height ? Cell + Out.Width : INDEX_NONE};
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const int32 Other = Next[Side];
			if (Other == INDEX_NONE)
			{
				continue;
			}
			for (const int32 A : Out.ByCell[Cell])
			{
				for (const int32 B : Out.ByCell[Other])
				{
					const FVector& P = Out.Floors[A].At;
					const FVector& Q = Out.Floors[B].At;
					const double Up = FMath::Max(P.Z, Q.Z) + Moves.StepCm + Ball + 1.0;
					FHitResult Hit;
					if (FMath::Abs(P.Z - Q.Z) <= Climb &&
						!World->SweepSingleByChannel(Hit, FVector(P.X, P.Y, Up), FVector(Q.X, Q.Y, Up), FQuat::Identity, ECC_Pawn, FCollisionShape::MakeSphere(Ball), Simple))
					{
						Parent[Root(Parent, A)] = Root(Parent, B);
						// A floor two layers of the next cell join still has only that one side walked.
						Out.Floors[A].Sides |= 1 << Side;
						Out.Floors[B].Sides |= 1 << (Side + 2);
					}
				}
			}
		}
	}
	TMap<int32, int32> PlatformOf;
	TArray<TMap<AActor*, int32>> Votes;
	for (int32 F = 0; F < Out.Floors.Num(); ++F)
	{
		const int32 R = Root(Parent, F);
		int32* Known = PlatformOf.Find(R);
		const int32 P = Known ? *Known : PlatformOf.Add(R, Out.Platforms.AddDefaulted());
		if (!Known)
		{
			Votes.AddDefaulted();
		}
		FFloor& Floor = Out.Floors[F];
		Floor.Platform = P;
		FPlatform& Platform = Out.Platforms[P];
		Platform.Floors.Add(F);
		Platform.Box += Floor.At;
		if (Floor.Sides != 0xF)
		{
			Platform.Edge.Add(F);
		}
		++Votes[P].FindOrAdd(Floor.Actor);
	}
	for (int32 P = 0; P < Out.Platforms.Num(); ++P)
	{
		int32 Most = 0;
		for (const TPair<AActor*, int32>& Vote : Votes[P])
		{
			if (Vote.Value > Most)
			{
				Most = Vote.Value;
				Out.Platforms[P].Actor = Vote.Key;
			}
		}
	}
	return true;
}
} // namespace McpTraversal
