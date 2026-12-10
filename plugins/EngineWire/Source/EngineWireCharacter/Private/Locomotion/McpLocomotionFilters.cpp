// Copyright (c) 2025 EngineWire Contributors
//
// The locomotion tracks' coverage, bank, followers and ground: engine-free, unit-tested in McpLocomotionTests.

#include "Locomotion/McpLocomotion.h"

#include "Algo/Reverse.h"

namespace McpLocomotion
{
int32 FCoverage::Holes() const
{
	int32 N = 0;
	for (const FRingCoverage& R : Rings) N += R.HolesDeg.Num();
	return N;
}

FCoverage Cover(const TArray<FClipMotion>& Clips, int32 Sectors, const TArray<double>& Edges, double IdleSpeed)
{
	FCoverage Out;
	Out.Sectors = FMath::Clamp(Sectors, 1, 72);
	TArray<double> Bounds = Edges;
	const bool bAuto = Bounds.Num() < 2;
	if (bAuto) Bounds = {IdleSpeed, 250.0, 500.0, 1e9};
	Bounds.Sort();
	for (int32 R = 0; R + 1 < Bounds.Num(); ++R)
	{
		FRingCoverage Ring;
		Ring.Low = Bounds[R];
		Ring.High = Bounds[R + 1];
		for (int32 C = 0; C < Clips.Num(); ++C)
		{
			if (Clips[C].Speed >= Ring.Low && Clips[C].Speed < Ring.High && Clips[C].Speed >= IdleSpeed) Ring.Clips.Add(C);
		}
		if (bAuto && Ring.Clips.IsEmpty()) continue;
		const double Width = 360.0 / Out.Sectors;
		TArray<double> Dirs;
		for (int32 C : Ring.Clips) Dirs.Add(FRotator::NormalizeAxis(Clips[C].DirectionDeg));
		Dirs.Sort();
		for (int32 S = 0; S < Out.Sectors; ++S)
		{
			const double Centre = FRotator::NormalizeAxis(S * Width);
			bool bCovered = false;
			for (double D : Dirs) bCovered |= FMath::Abs(FRotator::NormalizeAxis(D - Centre)) <= 0.5 * Width + 1e-6;
			if (!bCovered) Ring.HolesDeg.Add(Centre);
		}
		Ring.MaxGapDeg = Dirs.IsEmpty() ? 360.0 : 0.0;
		for (int32 I = 0; I < Dirs.Num(); ++I)
		{
			const double Next = I + 1 < Dirs.Num() ? Dirs[I + 1] : Dirs[0] + 360.0;
			Ring.MaxGapDeg = FMath::Max(Ring.MaxGapDeg, Next - Dirs[I]);
		}
		Out.Rings.Add(Ring);
	}
	for (const FClipMotion& C : Clips) Out.bIdle |= C.Speed < IdleSpeed;
	return Out;
}

double BankAngleDeg(double Speed, double TurnRate, double Gravity, double MaxDeg)
{
	const double Deg = FMath::RadiansToDegrees(FMath::Atan2(Speed * TurnRate, FMath::Max(Gravity, 1e-6)));
	return FMath::Clamp(Deg, -MaxDeg, MaxDeg);
}

double JuryBoundHz(double Zeta, double Dt)
{
	return 2.0 * (FMath::Sqrt(Zeta * Zeta + 1.0) - Zeta) / FMath::Max(Dt, 1e-6) / (2.0 * PI);
}

double FFollower::Step(double Target, double Dt)
{
	// Nine tenths of the bound, as the ragdoll's drives: at the bound's edge a step still rings.
	const double W = 2.0 * PI * FMath::Min(Hz, 0.9 * JuryBoundHz(1.0, Dt));
	Velocity += Dt * (-W * W * (Value - Target) - 2.0 * W * Velocity);
	Value += Dt * Velocity;
	return Value;
}

TArray<double> ZeroPhase(const TArray<double>& X, double Hz, double Dt, bool bLoop)
{
	const int32 N = X.Num();
	if (N == 0) return X;
	TArray<double> Long;
	for (int32 C = 0; C < (bLoop ? 3 : 1); ++C) Long.Append(X);
	auto Pass = [&](TArray<double>& Y)
	{
		FFollower F;
		F.Hz = Hz;
		F.Reset(Y[0]);
		for (double& V : Y) V = F.Step(V, Dt);
	};
	Pass(Long);
	Algo::Reverse(Long);
	Pass(Long);
	Algo::Reverse(Long);
	return bLoop ? TArray<double>(Long.GetData() + N, N) : Long;
}

TArray<double> LowerEnvelope(const TArray<double>& X, double Hz, double Dt, bool bLoop)
{
	TArray<double> Y = X;
	for (int32 It = 0; It < 3; ++It)
	{
		Y = ZeroPhase(Y, Hz, Dt, bLoop);
		for (int32 I = 0; I < Y.Num(); ++I) Y[I] = FMath::Min(Y[I], X[I]);
	}
	return Y;
}

double FGround::HeightAt(const FVector2D& XY) const
{
	const double D = FVector2D::DotProduct(XY, Along.GetSafeNormal()) - Start;
	if (D <= 0.0) return 0.0;
	if (Run > 0.0)
	{
		int32 Step = FMath::FloorToInt(D / Run) + 1;
		if (Steps > 0) Step = FMath::Min(Step, Steps);
		return Step * Rise;
	}
	return D * FMath::Tan(FMath::DegreesToRadians(SlopeDeg));
}

FGround FGround::Toward(const FVector2D& Travel, const FVector2D& Forward) const
{
	FGround G = *this;
	if (!G.bAlongGiven) G.Along = Travel.Size() > 1.0 ? Travel.GetSafeNormal() : Forward.GetSafeNormal();
	G.bAlongGiven = true;
	return G;
}

TArray<FPlant> Plants(const TArray<bool>& Contact, bool bLoop)
{
	TArray<FPlant> Out;
	const int32 N = Contact.Num();
	int32 I = 0;
	while (I < N)
	{
		if (!Contact[I]) { ++I; continue; }
		FPlant P;
		P.First = I;
		while (I + 1 < N && Contact[I + 1]) ++I;
		P.Last = I;
		Out.Add(P);
		++I;
	}
	// A loop planted across its wrap is one plant from the last run's start to the first run's end.
	if (bLoop && Out.Num() > 1 && Out[0].First == 0 && Out.Last().Last == N - 1)
	{
		Out[0].First = Out.Last().First;
		Out.Pop();
	}
	return Out;
}

double ReleaseWeight(double Since, double Blend)
{
	if (Since <= 0.0) return 1.0;
	if (Blend <= 0.0 || Since >= Blend) return 0.0;
	const double X = 1.0 - Since / Blend;
	return X * X * (3.0 - 2.0 * X);
}
} // namespace McpLocomotion
