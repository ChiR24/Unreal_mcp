// Copyright (c) 2025 EngineWire Contributors
//
// The locomotion tracks' contact trigger, skate measure and carry: engine-free, unit-tested in McpLocomotionTests.

#include "Locomotion/McpLocomotion.h"

namespace McpLocomotion
{
TArray<bool> Contacts(const TArray<double>& Height, const TArray<double>& Lift, const TArray<double>& Speed, const FTrigger& Trigger, double Dt, bool bLoop)
{
	const int32 N = Height.Num();
	TArray<bool> Out;
	Out.SetNumZeroed(N);
	if (N == 0) return Out;
	const bool bL = Trigger.bLift && Lift.Num() == N;
	const bool bS = Trigger.bSpeed && Speed.Num() == N;
	auto Low = [&](int32 I) { return Height[I] <= Trigger.HeightOn && (!bL || Lift[I] <= Trigger.LiftOn) && (!bS || Speed[I] <= Trigger.SpeedOn); };
	auto High = [&](int32 I) { return Height[I] > Trigger.HeightOff || (bL && Lift[I] > Trigger.LiftOff) || (bS && Speed[I] > Trigger.SpeedOff); };
	auto Run = [&](bool bStart)
	{
		bool bOn = bStart;
		for (int32 I = 0; I < N; ++I)
		{
			if (!bOn && Low(I)) bOn = true;
			else if (bOn && High(I)) bOn = false;
			Out[I] = bOn;
		}
		return bOn;
	};
	// A first sample between the thresholds reads as the side it is nearer to; a loop then replays from its end state.
	const bool bFirst = Low(0) || (!High(0) && Height[0] <= 0.5 * (Trigger.HeightOn + Trigger.HeightOff));
	const bool bEnd = Run(bFirst);
	if (bLoop && bEnd != bFirst) Run(bEnd);
	// Dwell: a plant shorter than MinPlant is a foot passing the ground, not standing on it.
	for (const FPlant& P : Plants(Out, bLoop))
	{
		const int32 Span = P.Last >= P.First ? P.Last - P.First + 1 : N - P.First + P.Last + 1;
		if (Span * Dt >= Trigger.MinPlant || Span >= N) continue;
		for (int32 S = 0; S < Span; ++S) Out[(P.First + S) % N] = false;
	}
	return Out;
}

TArray<double> VerticalSpeed(const TArray<FVector3d>& Path, double Dt)
{
	const int32 N = Path.Num();
	TArray<double> Out;
	Out.SetNumZeroed(N);
	if (N < 2 || Dt <= 0.0) return Out;
	for (int32 I = 0; I < N; ++I)
	{
		const int32 A = FMath::Max(I - 1, 0), B = FMath::Min(I + 1, N - 1);
		Out[I] = FMath::Abs(Path[B].Z - Path[A].Z) / ((B - A) * Dt);
	}
	return Out;
}

TArray<double> HorizontalSpeed(const TArray<FVector3d>& Path, double Dt, bool bLoop)
{
	const int32 N = Path.Num();
	TArray<double> Out;
	Out.SetNumZeroed(N);
	if (N < 2 || Dt <= 0.0) return Out;
	auto Flat = [](const FVector3d& V) { return FVector2D(V.X, V.Y).Size(); };
	for (int32 I = 0; I < N; ++I)
	{
		if (I > 0 && I < N - 1) Out[I] = Flat(Path[I + 1] - Path[I - 1]) / (2.0 * Dt);
		// A loop's first and last samples are one pose: the neighbours across the wrap are its second and next-to-last.
		else if (bLoop && N > 2) Out[I] = Flat(Path[1] - Path[N - 2]) / (2.0 * Dt);
		else Out[I] = I == 0 ? Flat(Path[1] - Path[0]) / Dt : Flat(Path[N - 1] - Path[N - 2]) / Dt;
	}
	return Out;
}

FSkate MeasureSkate(const TArray<double>& Speed, const TArray<bool>& Contact, double Dt, double Threshold)
{
	FSkate S;
	TArray<double> Planted;
	for (int32 I = 0; I < Speed.Num() && I < Contact.Num(); ++I)
	{
		if (!Contact[I]) continue;
		++S.ContactSamples;
		Planted.Add(Speed[I]);
		S.Distance += Speed[I] * Dt;
		if (Speed[I] > Threshold) ++S.SkateSamples;
		if (Speed[I] > S.MaxSpeed || S.WorstSample == INDEX_NONE)
		{
			S.MaxSpeed = Speed[I];
			S.WorstSample = I;
		}
	}
	if (Planted.Num() > 0)
	{
		double Sum = 0.0;
		for (double V : Planted) Sum += V;
		S.MeanSpeed = Sum / Planted.Num();
		Planted.Sort();
		S.P95Speed = Planted[FMath::Clamp(FMath::CeilToInt(0.95 * Planted.Num()) - 1, 0, Planted.Num() - 1)];
	}
	return S;
}

FVector3d CarryOffset(const FCarry& Carry, double T)
{
	const double W = Carry.TurnRate;
	const double Th = W * T;
	// The rate itself first: inlined into a caller whose rate is a constant 0, the divisions below are an error to MSVC
	// (C4723) although the angle's own test already keeps them from running.
	if (W == 0.0 || FMath::Abs(Th) < 1e-9) return FVector3d(Carry.Velocity.X * T, Carry.Velocity.Y * T, 0.0);
	// The integral of R(w t) V from 0 to T, R the turn about up (X toward Y, the engine's yaw).
	const double S = FMath::Sin(Th), C = FMath::Cos(Th);
	return FVector3d((S * Carry.Velocity.X - (1.0 - C) * Carry.Velocity.Y) / W, ((1.0 - C) * Carry.Velocity.X + S * Carry.Velocity.Y) / W, 0.0);
}

FQuat CarryTurn(const FCarry& Carry, double T)
{
	return FQuat(FVector3d::ZAxisVector, Carry.TurnRate * T);
}

FVector3d ToWorld(const FCarry& Carry, double T, const FVector3d& Component)
{
	return CarryTurn(Carry, T).RotateVector(Component) + CarryOffset(Carry, T);
}

FVector2D FitCarry(const TArray<TArray<FVector3d>>& Paths, const TArray<TArray<bool>>& Contact, double Dt, double TurnRate)
{
	TArray<FVector2D> R;
	for (int32 P = 0; P < Paths.Num() && P < Contact.Num(); ++P)
	{
		const TArray<FVector3d>& Path = Paths[P];
		for (int32 I = 1; I + 1 < Path.Num(); ++I)
		{
			if (!Contact[P].IsValidIndex(I) || !Contact[P][I]) continue;
			const FVector3d D = (Path[I + 1] - Path[I - 1]) / (2.0 * Dt);
			// p' + w (up x p): up x (x, y) = (-y, x).
			R.Add(FVector2D(D.X - TurnRate * Path[I].Y, D.Y + TurnRate * Path[I].X));
		}
	}
	if (R.IsEmpty()) return FVector2D::ZeroVector;
	FVector2D M = FVector2D::ZeroVector;
	for (const FVector2D& X : R) M += X;
	M /= R.Num();
	// Weiszfeld: the point minimising the summed distance, as the fixed point of distance-weighted means.
	for (int32 It = 0; It < 100; ++It)
	{
		FVector2D Sum = FVector2D::ZeroVector;
		double Den = 0.0;
		for (const FVector2D& X : R)
		{
			const double W = 1.0 / FMath::Max((X - M).Size(), 1e-3);
			Sum += W * X;
			Den += W;
		}
		const FVector2D Next = Sum / Den;
		const bool bDone = (Next - M).Size() < 1e-4;
		M = Next;
		if (bDone) break;
	}
	return -M;
}
} // namespace McpLocomotion
