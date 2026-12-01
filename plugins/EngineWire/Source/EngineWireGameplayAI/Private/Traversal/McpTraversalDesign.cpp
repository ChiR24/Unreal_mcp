// Copyright (c) 2025 EngineWire Contributors
//
// A parkour course designed to a difficulty: a line of square pillars, each hop asking Difficulty of the character's
// top speed (and, going up, no more than Difficulty of its jump height). A hop's rise is drawn up, level or down; its
// air time follows from the jump, its length is Difficulty x top speed x air time, measured between the take-off and the
// landing, each set the capsule's radius and 10 cm in from its pillar's edge. A jump up keeps the capsule's leading
// side clear of the ledge (it must travel 2R + 10 past the take-off edge after rising past the ledge's height) or is
// drawn again lower. Every pillar stands higher above the ground than the jump reaches, so a fall cannot climb back in
// part way, and no pillar comes within one and a half widths of another.

#include "Traversal/McpTraversalDesign.h"

#include "Engine/World.h"

namespace McpTraversal
{
double GroundBelow(UWorld* World, const FVector& At, const FCollisionQueryParams& Params)
{
	FHitResult Hit;
	return World->LineTraceSingleByChannel(Hit, At, At - FVector(0.0, 0.0, 100000.0), ECC_Pawn, Params) ? Hit.ImpactPoint.Z : TNumericLimits<double>::Lowest();
}

bool Design(UWorld* World, const FMoves& M, const FCourseSpec& Spec, TArray<FPillar>& Out, FString& Error)
{
	const FCollisionQueryParams Params = QueryParams(World);
	FRandomStream Random(Spec.Seed);
	const double Half = 0.5 * Spec.SizeCm, Inset = M.RadiusCm + 10.0, Clear = M.Apex() + 30.0;
	if (Half - Inset < 5.0)
	{
		Error = FString::Printf(TEXT("platformCm %.0f leaves no room to stand: it needs at least %.0f for this capsule."), Spec.SizeCm, 2.0 * (Inset + 5.0));
		return false;
	}
	Out.Reset();
	const double Ground0 = GroundBelow(World, Spec.Start + FVector(0.0, 0.0, 50.0), Params);
	if (Ground0 == TNumericLimits<double>::Lowest())
	{
		Error = TEXT("from: there is no ground under it to stand the first pillar on.");
		return false;
	}
	Out.Add({FVector(Spec.Start.X, Spec.Start.Y, Ground0 + FMath::Max(Spec.StartHeightCm, Clear)), Spec.Yaw, Ground0});
	for (int32 Hop = 0; Hop < Spec.Hops; ++Hop)
	{
		const FPillar& Here = Out.Last();
		bool bPlaced = false;
		for (int32 Attempt = 0; Attempt < 12 && !bPlaced; ++Attempt)
		{
			const double Toward = Spec.bTo ? FMath::RadiansToDegrees(FMath::Atan2(Spec.To.Y - Here.Top.Y, Spec.To.X - Here.Top.X)) : Spec.Yaw;
			const double Yaw = Toward + Random.FRandRange(-25.0, 25.0);
			const int32 Kind = Attempt >= 8 ? 0 : Random.RandRange(0, 2);
			double Rise = Kind == 1 ? M.Apex() * Spec.Difficulty * Random.FRandRange(0.3, 0.8) : Kind == 2 ? -M.Apex() * Random.FRandRange(0.3, 1.0) : 0.0;
			Rise *= FMath::Pow(0.7, Attempt % 8);
			double Seconds = 0.0;
			if (!LandingSeconds(M.JumpCmS, Rise, M.GravityCmS2, Seconds) || Seconds <= 0.0)
			{
				continue;
			}
			const double Across = Spec.Difficulty * M.SpeedCmS * Seconds;
			if (Rise > 0.0)
			{
				const double Up = (M.JumpCmS - FMath::Sqrt(M.JumpCmS * M.JumpCmS - 2.0 * M.GravityCmS2 * Rise)) / M.GravityCmS2;
				if (Across * (1.0 - Up / Seconds) < 2.0 * M.RadiusCm + 10.0)
				{
					continue;
				}
			}
			const FVector Way = FRotator(0.0, Yaw, 0.0).Vector();
			const FVector Takeoff = Here.Top + Way * (Half - Inset);
			const FVector Landing = Takeoff + Way * Across + FVector(0.0, 0.0, Rise);
			const FVector Top = Landing + Way * (Half - Inset);
			const double Ground = GroundBelow(World, Top - FVector(0.0, 0.0, 1.0), Params);
			const bool bApart = !Out.ContainsByPredicate([&](const FPillar& Each) { return FVector::Dist2D(Each.Top, Top) < 1.5 * Spec.SizeCm; });
			if (!bApart || (Ground != TNumericLimits<double>::Lowest() && Top.Z - Ground < Clear))
			{
				continue;
			}
			Out.Add({Top, Yaw, Ground == TNumericLimits<double>::Lowest() ? Top.Z - 50.0 : Ground});
			bPlaced = true;
		}
		if (!bPlaced)
		{
			Error = FString::Printf(TEXT("No room for hop %d: every try met a pillar already placed or ground too high to keep the fall unclimbable."), Hop);
			return false;
		}
	}
	return true;
}
} // namespace McpTraversal
