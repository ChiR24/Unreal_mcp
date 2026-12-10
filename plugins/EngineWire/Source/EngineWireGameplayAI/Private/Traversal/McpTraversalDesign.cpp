// Copyright (c) 2025 EngineWire Contributors
//
// A parkour course designed to a difficulty: a line of square pillars, each hop asking Difficulty of the character's
// top speed (and, going up, no more than Difficulty of its jump height). A hop's rise is drawn up, level or down; its
// air time follows from the jump, its length is Difficulty x top speed x air time, measured between the take-off and the
// landing, each set the capsule's radius and 10 cm in from its pillar's edge. A jump up keeps the capsule's leading
// side clear of the ledge (it must travel 2R + 10 past the take-off edge after rising past the ledge's height) or is
// drawn again lower. Every pillar stands higher above the ground than the jump reaches, so a fall cannot climb back in
// part way, no pillar comes within one and a half widths of another, and none is in reach of an earlier pillar but the
// one before it (verify_traversal would find that hop skippable). A pillar stands on the highest floor under its whole
// top, so its column never passes through the level, and none starts inside or under it. With a goal, hops are drawn
// up or down more often by the climb still owed to reach its height.

#include "Traversal/McpTraversalDesign.h"

#include "Engine/World.h"

namespace McpTraversal
{
double GroundBelow(UWorld* World, const FVector& At, const FCollisionQueryParams& Params)
{
	FHitResult Hit;
	return World->LineTraceSingleByChannel(Hit, At, At - FVector(0.0, 0.0, 100000.0), ECC_Pawn, Params) ? Hit.ImpactPoint.Z : TNumericLimits<double>::Lowest();
}

namespace
{
// The gap between two pillar tops seen from above: the least distance between their squares, each turned by its yaw.
// For two convex shapes apart it is met at a corner of one of them.
double SquareGap(const FVector& A, double YawA, const FVector& B, double YawB, double Half)
{
	const FVector2D Signs[] = {FVector2D(1.0, 1.0), FVector2D(1.0, -1.0), FVector2D(-1.0, -1.0), FVector2D(-1.0, 1.0)};
	const auto Off = [Half](const FVector2D& P, const FVector& At, double Yaw)
	{
		const FVector2D L = (P - FVector2D(At)).GetRotated(-Yaw);
		return FVector2D(FMath::Max(FMath::Abs(L.X) - Half, 0.0), FMath::Max(FMath::Abs(L.Y) - Half, 0.0)).Size();
	};
	double Gap = TNumericLimits<double>::Max();
	for (const FVector2D& Sign : Signs)
	{
		Gap = FMath::Min3(Gap, Off(FVector2D(A) + (Sign * Half).GetRotated(YawA), B, YawB), Off(FVector2D(B) + (Sign * Half).GetRotated(YawB), A, YawA));
	}
	return Gap;
}

// Whether a full-speed jump may carry from one pillar to another top as verify_traversal judges it, where the capsule
// stands with its middle anywhere over a top: the gap between the two squares against full speed times the air time.
bool InReach(const FMoves& M, const FPillar& From, const FVector& To, double ToYaw, double Half)
{
	double Seconds = 0.0;
	return LandingSeconds(M.JumpCmS, To.Z - From.Top.Z, M.GravityCmS2, Seconds)
		&& SquareGap(From.Top, From.Yaw, To, ToYaw, Half) <= M.SpeedCmS * Seconds + 10.0;
}

// The highest floor under a pillar's whole top: a thin box its size, swept down from just under the top, meets it.
// Lowest double when nothing is below; Hit.bStartPenetrating when the top itself is inside the level.
double FootprintGround(UWorld* World, const FVector& Top, double Yaw, double Half, const FCollisionQueryParams& Params, FHitResult& Hit)
{
	const FVector From = Top - FVector(0.0, 0.0, 3.0);
	return World->SweepSingleByChannel(Hit, From, From - FVector(0.0, 0.0, 100000.0), FRotator(0.0, Yaw, 0.0).Quaternion(), ECC_Pawn,
		FCollisionShape::MakeBox(FVector(Half, Half, 1.0)), Params) ? Hit.Location.Z - 1.0 : TNumericLimits<double>::Lowest();
}

// What the top itself passes through, or hangs over it within a standing capsule's height (a top inside a closed mesh
// meets its roof too): the box starts overlapping FootprintGround's, so a ledge thinner than both boxes, at the top's own
// height, cannot pass between them.
const AActor* Covered(UWorld* World, const FVector& Top, double Yaw, double Half, double Height, const FCollisionQueryParams& Params)
{
	FHitResult Hit;
	const bool bHit = World->SweepSingleByChannel(Hit, Top - FVector(0.0, 0.0, 2.5), Top + FVector(0.0, 0.0, 3.0 + Height), FRotator(0.0, Yaw, 0.0).Quaternion(),
		ECC_Pawn, FCollisionShape::MakeBox(FVector(Half, Half, 1.0)), Params);
	return bHit ? Hit.GetActor() : nullptr;
}
} // namespace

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
	const FVector Top0(Spec.Start.X, Spec.Start.Y, Ground0 + FMath::Max(Spec.StartHeightCm, Clear));
	FHitResult Under;
	const double Floor0 = FootprintGround(World, Top0, Spec.Yaw, Half, Params, Under);
	const AActor* Over0 = Covered(World, Top0, Spec.Yaw, Half, 2.0 * M.HalfHeightCm, Params);
	if (Under.bStartPenetrating || Floor0 > Ground0 + 5.0 || Over0)
	{
		const AActor* In = Over0 ? Over0 : Under.GetActor();
		Error = FString::Printf(TEXT("from: the first pillar would stand inside or under %s; move from clear of it."), In ? *In->GetActorLabel() : TEXT("the level"));
		return false;
	}
	Out.Add({Top0, Spec.Yaw, Ground0});
	for (int32 Hop = 0; Hop < Spec.Hops; ++Hop)
	{
		const FPillar& Here = Out.Last();
		bool bPlaced = false;
		int32 Crowded = 0, Skippable = 0, Inside = 0, Climbable = 0;
		TSet<FString> Insides;
		for (int32 Attempt = 0; Attempt < 12 && !bPlaced; ++Attempt)
		{
			const double Toward = Spec.bTo ? FMath::RadiansToDegrees(FMath::Atan2(Spec.To.Y - Here.Top.Y, Spec.To.X - Here.Top.X)) : Spec.Yaw;
			const double Yaw = Toward + Random.FRandRange(-25.0, 25.0);
			// With a goal, the rise leans toward its height: the climb (or fall) still owed per hop, against an average
			// drawn rise, sets how often a hop is drawn up (or down) rather than at random.
			const double Owed = Spec.bTo ? (Spec.To.Z - Here.Top.Z) / FMath::Max(Spec.Hops - Hop, 1) : 0.0;
			const double Lean = FMath::Clamp(Owed > 0.0 ? Owed / (0.55 * M.Apex() * Spec.Difficulty) : Owed / (0.65 * M.Apex()), -1.0, 1.0);
			const double Draw = Random.FRand();
			const int32 Kind = Attempt >= 8 ? 0 : Draw < FMath::Abs(Lean) ? (Lean > 0.0 ? 1 : 2) : Random.RandRange(0, 2);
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
			FHitResult Hit;
			const double Ground = FootprintGround(World, Top, Yaw, Half, Params, Hit);
			const bool bApart = !Out.ContainsByPredicate([&](const FPillar& Each) { return FVector::Dist2D(Each.Top, Top) < 1.5 * Spec.SizeCm; });
			const bool bUnskippable = bApart && !Out.ContainsByPredicate([&](const FPillar& Each) { return &Each != &Here && InReach(M, Each, Top, Yaw, Half); });
			Crowded += !bApart;
			Skippable += bApart && !bUnskippable;
			const AActor* Over = bUnskippable && !Hit.bStartPenetrating ? Covered(World, Top, Yaw, Half, 2.0 * M.HalfHeightCm, Params) : nullptr;
			const bool bInside = bUnskippable && (Hit.bStartPenetrating || Over);
			if (bInside)
			{
				++Inside;
				const AActor* In = Over ? Over : Hit.GetActor();
				Insides.Add(In ? In->GetActorLabel() : TEXT("the level"));
			}
			const bool bHigh = bUnskippable && !bInside && Ground != TNumericLimits<double>::Lowest() && Top.Z - Ground < Clear;
			Climbable += bHigh;
			if (!bUnskippable || bInside || bHigh)
			{
				continue;
			}
			const double Bottom = Ground == TNumericLimits<double>::Lowest() ? Top.Z - 50.0 : Ground;
			Out.Add({Top, Yaw, Bottom});
			bPlaced = true;
		}
		if (!bPlaced)
		{
			Error = FString::Printf(TEXT("No room for hop %d: of 12 tries %d came too near a pillar already placed, %d in reach of an earlier pillar than the last, %d inside or under %s, and %d over ground too high to keep a fall unclimbable (the rest could not make the rise)."),
				Hop, Crowded, Skippable, Inside, Insides.IsEmpty() ? TEXT("the level") : *FString::Join(Insides.Array(), TEXT(", ")), Climbable);
			return false;
		}
	}
	return true;
}
} // namespace McpTraversal
