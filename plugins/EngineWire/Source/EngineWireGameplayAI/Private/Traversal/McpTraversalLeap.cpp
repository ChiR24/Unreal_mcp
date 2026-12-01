// Copyright (c) 2025 EngineWire Contributors
//
// One hop through the air. With upward speed Vz the feet rise Vz t - g t^2 / 2, so they come down to a floor Dz higher
// at t = (Vz + sqrt(Vz^2 - 2 g Dz)) / g, and reaching a floor D across takes level speed D / t, which the character
// has when it is no more than its top speed. The capsule (a centimetre thinner, its feet three above the arc so the
// take-off and landing floors are not touched) is then swept along the arc in pieces of a thirtieth of a second.

#include "Traversal/McpTraversal.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"

namespace McpTraversal
{
namespace
{
constexpr double LiftCm = 3.0;

FArc Try(UWorld* World, const FMoves& Moves, const FVector& From, const FVector& To, double Vz, const FCollisionQueryParams& Params)
{
	FArc Arc;
	Arc.From = From;
	Arc.To = To;
	Arc.bJump = Vz > 0.0;
	const double G = Moves.GravityCmS2;
	const double Across = FVector::Dist2D(From, To), Rise = To.Z - From.Z;
	double Seconds = 0.0;
	if (!LandingSeconds(Vz, Rise, G, Seconds))
	{
		Arc.Problem = TEXT("too_high");
		Arc.ShortCm = Rise - Vz * Vz / (2.0 * G);
		Arc.Effort = Moves.Apex() > 0.0 ? Rise / Moves.Apex() : 1e9;
		return Arc;
	}
	const double Need = Across / FMath::Max(Seconds, 1e-6);
	const FVector Level = (To - From).GetSafeNormal2D();
	Arc.Seconds = Seconds;
	Arc.Velocity = Level * Need + FVector(0.0, 0.0, Vz);
	Arc.Effort = FMath::Max(Moves.SpeedCmS > 0.0 ? Need / Moves.SpeedCmS : 1e9, Rise > 0.0 && Moves.Apex() > 0.0 ? Rise / Moves.Apex() : 0.0);
	if (Need > Moves.SpeedCmS + 1e-6)
	{
		Arc.Problem = TEXT("too_far");
		Arc.ShortCm = Across - Moves.SpeedCmS * Seconds;
		return Arc;
	}
	const double Fall = Vz * Vz / (2.0 * G) - Rise;
	if (Moves.MaxDropCm > 0.0 && Fall > Moves.MaxDropCm)
	{
		Arc.Problem = TEXT("fatal_drop");
		Arc.ShortCm = Fall - Moves.MaxDropCm;
		return Arc;
	}
	const FCollisionShape Shape = FCollisionShape::MakeCapsule(FMath::Max(Moves.RadiusCm - 1.0, 1.0), FMath::Max(Moves.HalfHeightCm - 1.0, 1.0));
	const FVector Centre = From + FVector(0.0, 0.0, Moves.HalfHeightCm + LiftCm);
	const auto At = [&](double T) { return Centre + Level * (Need * T) + FVector(0.0, 0.0, Vz * T - 0.5 * G * T * T); };
	const int32 Pieces = FMath::Clamp(FMath::CeilToInt(Seconds * 30.0), 4, 120);
	for (int32 Piece = 0; Piece < Pieces; ++Piece)
	{
		FHitResult Hit;
		if (World->SweepSingleByChannel(Hit, At(Seconds * Piece / Pieces), At(Seconds * (Piece + 1) / Pieces), FQuat::Identity, ECC_Pawn, Shape, Params))
		{
			Arc.Problem = TEXT("blocked");
			Arc.Hit = Hit.ImpactPoint;
			return Arc;
		}
	}
	Arc.bOk = true;
	return Arc;
}
} // namespace

bool LandingSeconds(double Vz, double Dz, double Gravity, double& Seconds)
{
	const double Discriminant = Vz * Vz - 2.0 * Gravity * Dz;
	if (Discriminant < 0.0 || Gravity <= 0.0)
	{
		return false;
	}
	Seconds = (Vz + FMath::Sqrt(Discriminant)) / Gravity;
	return true;
}

FArc Leap(UWorld* World, const FMoves& Moves, const FVector& From, const FVector& To, const FCollisionQueryParams& Params)
{
	// A jump stays up longest, so when nothing works its attempt says how near the hop came.
	const FArc Jump = Try(World, Moves, From, To, Moves.JumpCmS, Params);
	if (To.Z < From.Z - 1.0)
	{
		const FArc Drop = Try(World, Moves, From, To, 0.0, Params);
		if (Drop.bOk && (!Jump.bOk || Drop.Effort <= Jump.Effort))
		{
			return Drop;
		}
	}
	return Jump;
}

FCollisionQueryParams QueryParams(UWorld* World)
{
	FCollisionQueryParams Params(SCENE_QUERY_STAT(McpTraversal), false);
	for (TActorIterator<APawn> It(World); It; ++It)
	{
		Params.AddIgnoredActor(*It);
	}
	return Params;
}
} // namespace McpTraversal
