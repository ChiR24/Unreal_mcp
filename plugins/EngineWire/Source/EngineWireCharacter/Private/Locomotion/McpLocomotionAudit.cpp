// Copyright (c) 2025 EngineWire Contributors
//
// audit_locomotion's oracle over one clip. An in-place clip is carried by the velocity its planted feet imply (the
// geometric median over every planted sample, the turn rate known) or by the one given, the capsule riding the ground
// (flat, a slope or stairs, climbing the way the clip travels unless along is given). Each contact point is planted by a
// Schmitt trigger on its height over the ground under it, above its own rest height, and its vertical speed, and skates
// on every planted sample whose world-space horizontal speed is over the threshold (12 cm/s by default).

#include "Locomotion/McpLocomotionClip.h"

#include "Animation/AnimSequence.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace McpLocomotion
{
FGround ReadGround(const TSharedPtr<FJsonObject>& Payload)
{
	FGround G;
	const TSharedPtr<FJsonObject>* O = nullptr;
	if (!Payload.IsValid() || !Payload->TryGetObjectField(TEXT("ground"), O) || !O) return G;
	const TArray<TSharedPtr<FJsonValue>>* Along = nullptr;
	if ((*O)->TryGetArrayField(TEXT("along"), Along) && Along && Along->Num() >= 2)
	{
		G.Along = FVector2D((*Along)[0]->AsNumber(), (*Along)[1]->AsNumber()).GetSafeNormal();
		G.bAlongGiven = !G.Along.IsNearlyZero();
		if (!G.bAlongGiven) G.Along = FVector2D(1.0, 0.0);
	}
	G.Start = McpCharJson::Number(*O, TEXT("start"), 0.0, -1e6, 1e6);
	G.Rise = McpCharJson::Number(*O, TEXT("rise"), 0.0, -100.0, 100.0);
	G.Run = McpCharJson::Number(*O, TEXT("run"), 0.0, 0.0, 1000.0);
	G.SlopeDeg = McpCharJson::Number(*O, TEXT("slopeDeg"), 0.0, -60.0, 60.0);
	G.Steps = static_cast<int32>(McpCharJson::Number(*O, TEXT("steps"), 0.0, 0.0, 10000.0));
	return G;
}

FAuditOptions ReadAuditOptions(const TSharedPtr<FJsonObject>& Payload)
{
	FAuditOptions A;
	A.SkateThreshold = McpCharJson::Number(Payload, TEXT("skateThreshold"), A.SkateThreshold, 0.0, 1000.0);
	A.Trigger.HeightOn = McpCharJson::Number(Payload, TEXT("contactHeight"), A.Trigger.HeightOn, 0.0, 100.0);
	A.Trigger.HeightOff = FMath::Max(A.Trigger.HeightOn, McpCharJson::Number(Payload, TEXT("releaseHeight"), 2.0 * A.Trigger.HeightOn, 0.0, 200.0));
	A.Trigger.LiftOn = McpCharJson::Number(Payload, TEXT("liftSpeed"), A.Trigger.LiftOn, 0.0, 1000.0);
	A.Trigger.LiftOff = FMath::Max(A.Trigger.LiftOn, McpCharJson::Number(Payload, TEXT("releaseLiftSpeed"), 2.0 * A.Trigger.LiftOn, 0.0, 2000.0));
	A.Trigger.MinPlant = McpCharJson::Number(Payload, TEXT("minPlant"), A.Trigger.MinPlant, 0.0, 1.0);
	A.TurnRate = FMath::DegreesToRadians(McpCharJson::Number(Payload, TEXT("turnRateDeg"), 0.0, -720.0, 720.0));
	A.MaxSkateRatio = McpCharJson::Number(Payload, TEXT("maxSkateRatio"), 0.0, 0.0, 1.0);
	if (Payload.IsValid()) Payload->TryGetBoolField(TEXT("trace"), A.bTrace);
	const TArray<TSharedPtr<FJsonValue>>* V = nullptr;
	if (Payload.IsValid() && Payload->TryGetArrayField(TEXT("velocity"), V) && V && V->Num() >= 2)
	{
		A.bVelocity = true;
		A.Velocity = FVector2D((*V)[0]->AsNumber(), (*V)[1]->AsNumber());
	}
	A.Ground = ReadGround(Payload);
	return A;
}

FClipAudit AuditClip(const FClip& Clip, const FBodyFrame& Body, const FAuditOptions& Options)
{
	FClipAudit A;
	const int32 NP = Clip.Paths.Num();
	const int32 N = Clip.Root.Num();
	TArray<TArray<double>> Heights;
	// Contacts of each path read as heights over Floor (and their rate): a planted point rests on the floor it is read on.
	auto PlantedBy = [&](const TArray<TArray<FVector3d>>& Paths, TFunctionRef<double(const FVector3d&)> Floor)
	{
		TArray<TArray<bool>> C;
		Heights.Reset();
		for (int32 P = 0; P < NP; ++P)
		{
			TArray<double> H;
			TArray<FVector3d> OverFloor;
			double Rest = TNumericLimits<double>::Max();
			for (const FVector3d& X : Paths[P])
			{
				H.Add(X.Z - Floor(X));
				OverFloor.Add(FVector3d(X.X, X.Y, H.Last()));
				Rest = FMath::Min(Rest, H.Last());
			}
			for (double& Each : H) Each -= Rest;
			Heights.Add(H);
			C.Add(Contacts(H, VerticalSpeed(OverFloor, Clip.Dt), TArray<double>(), Options.Trigger, Clip.Dt, Clip.bLoop));
		}
		return C;
	};
	const auto Level = [](const FVector3d&) { return 0.0; };
	const auto OnGround = [&](const FVector3d& X) { return A.Ground.HeightAt(FVector2D(X.X, X.Y)); };
	// The in-place clip carried at Carry over the ground: the capsule rides the ground under the carried origin.
	const auto Carried = [&]()
	{
		A.World.SetNum(NP);
		for (int32 P = 0; P < NP; ++P)
		{
			A.World[P].Reset();
			for (int32 I = 0; I < N; ++I)
			{
				const double T = I * Clip.Dt;
				const FVector3d O = CarryOffset(A.Carry, T);
				A.World[P].Add(ToWorld(A.Carry, T, Clip.Paths[P][I]) + FVector3d(0.0, 0.0, A.Ground.HeightAt(FVector2D(O.X, O.Y))));
			}
		}
	};
	if (Clip.bRootMotion)
	{
		A.World = Clip.Paths;
		const FVector3d Travel = Clip.Root.Last() - Clip.Root[0];
		A.Motion.Speed = FVector2D(Travel.X, Travel.Y).Size() / Clip.Length;
		A.Motion.DirectionDeg = DirectionOf(FVector2D(Travel.X, Travel.Y), Body.Forward);
		A.Carry.TurnRate = Clip.RootTurn / Clip.Length;
		A.Ground = Options.Ground.Toward(FVector2D(Travel.X, Travel.Y), Body.Forward);
	}
	else
	{
		A.Carry.TurnRate = Options.TurnRate;
		if (Options.bVelocity) A.Carry.Velocity = Options.Velocity;
		else if (Options.Ground.IsFlat())
		{
			// In component space a planted foot of an in-place clip slides back at the ground speed: that is the carry.
			A.Carry.Velocity = FitCarry(Clip.Paths, PlantedBy(Clip.Paths, Level), Clip.Dt, Options.TurnRate);
			A.bFitted = true;
		}
		else
		{
			// Over a slope or stairs a planted foot also sinks in component space as the capsule climbs, so the plants and
			// the carry are found together. First read against the ground's mean grade through the capsule (rise over run
			// for stairs), climbing the way the walk faces unless the ground's direction was given; then, until the carry
			// holds, the plants of the world paths that carry gives, and the carry their slide gives.
			const FGround Facing = Options.Ground.Toward(FVector2D::ZeroVector, Body.Forward);
			const double Grade = Facing.Run > 0.0 ? Facing.Rise / Facing.Run : FMath::Tan(FMath::DegreesToRadians(Facing.SlopeDeg));
			const auto Graded = [&](const FVector3d& X) { return Grade * FVector2D::DotProduct(FVector2D(X.X, X.Y), Facing.Along); };
			A.Carry.Velocity = FitCarry(Clip.Paths, PlantedBy(Clip.Paths, Graded), Clip.Dt, Options.TurnRate);
			for (int32 It = 0; It < 8; ++It)
			{
				A.Ground = Options.Ground.Toward(A.Carry.Velocity, Body.Forward);
				Carried();
				const FVector2D Next = FitCarry(Clip.Paths, PlantedBy(A.World, OnGround), Clip.Dt, Options.TurnRate);
				const bool bHeld = (Next - A.Carry.Velocity).Size() < 0.5;
				A.Carry.Velocity = Next;
				if (bHeld) break;
			}
			A.bFitted = true;
		}
		A.Ground = Options.Ground.Toward(A.Carry.Velocity, Body.Forward);
		Carried();
		A.Motion.Speed = A.Carry.Velocity.Size();
		A.Motion.DirectionDeg = DirectionOf(A.Carry.Velocity, Body.Forward);
	}
	A.Motion.Name = Clip.Sequence ? Clip.Sequence->GetName() : FString();
	A.Contact = PlantedBy(A.World, OnGround);
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (int32 P = 0; P < NP; ++P)
	{
		const TArray<double> Speed = HorizontalSpeed(A.World[P], Clip.Dt, false);
		const FSkate S = MeasureSkate(Speed, A.Contact[P], Clip.Dt, Options.SkateThreshold);
		A.Skate.Add(S);
		A.SkateSamples += S.SkateSamples;
		A.ContactSamples += S.ContactSamples;
		TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
		R->SetStringField(TEXT("bone"), Clip.Points[P].ToString());
		R->SetStringField(TEXT("limb"), Body.Limbs[Clip.PointLimb[P]].Name);
		R->SetStringField(TEXT("point"), Body.Limbs[Clip.PointLimb[P]].Ankle == Clip.Points[P] ? TEXT("ankle") : TEXT("ball"));
		R->SetNumberField(TEXT("plantedSamples"), S.ContactSamples);
		R->SetNumberField(TEXT("plants"), Plants(A.Contact[P], Clip.bLoop).Num());
		R->SetNumberField(TEXT("skateSamples"), S.SkateSamples);
		R->SetNumberField(TEXT("skateRatio"), S.ContactSamples > 0 ? McpCharJson::RoundTo(double(S.SkateSamples) / S.ContactSamples, 0.001) : 0.0);
		R->SetNumberField(TEXT("maxSpeed"), McpCharJson::RoundTo(S.MaxSpeed));
		R->SetNumberField(TEXT("p95Speed"), McpCharJson::RoundTo(S.P95Speed));
		R->SetNumberField(TEXT("meanSpeed"), McpCharJson::RoundTo(S.MeanSpeed));
		R->SetNumberField(TEXT("slideCm"), McpCharJson::RoundTo(S.Distance));
		if (S.WorstSample != INDEX_NONE) R->SetNumberField(TEXT("worstTime"), McpCharJson::RoundTo(S.WorstSample * Clip.Dt, 0.001));
		if (Options.bTrace)
		{
			const TArray<double> Lift = VerticalSpeed(A.World[P], Clip.Dt);
			TArray<TSharedPtr<FJsonValue>> Trace;
			for (int32 I = 0; I < N; ++I)
			{
				Trace.Add(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(McpCharJson::RoundTo(I * Clip.Dt, 0.001)),
					MakeShared<FJsonValueNumber>(McpCharJson::RoundTo(Heights[P][I])), MakeShared<FJsonValueNumber>(McpCharJson::RoundTo(Lift[I])), MakeShared<FJsonValueNumber>(McpCharJson::RoundTo(Speed[I])),
					MakeShared<FJsonValueNumber>(A.Contact[P][I] ? 1 : 0)}));
			}
			R->SetArrayField(TEXT("trace"), Trace);
		}
		Rows.Add(MakeShared<FJsonValueObject>(R));
	}
	A.bPass = A.SkateSamples <= Options.MaxSkateRatio * A.ContactSamples && A.ContactSamples > 0;
	TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
	J->SetStringField(TEXT("animation"), Clip.Sequence ? Clip.Sequence->GetPathName() : FString());
	J->SetBoolField(TEXT("rootMotion"), Clip.bRootMotion);
	J->SetBoolField(TEXT("loop"), Clip.bLoop);
	J->SetNumberField(TEXT("samples"), N);
	J->SetNumberField(TEXT("sampleRate"), McpCharJson::RoundTo(1.0 / Clip.Dt, 0.1));
	TSharedPtr<FJsonObject> Move = MakeShared<FJsonObject>();
	Move->SetNumberField(TEXT("speed"), McpCharJson::RoundTo(A.Motion.Speed));
	Move->SetNumberField(TEXT("directionDeg"), McpCharJson::RoundTo(A.Motion.DirectionDeg));
	Move->SetNumberField(TEXT("turnRateDeg"), McpCharJson::RoundTo(FMath::RadiansToDegrees(A.Carry.TurnRate)));
	Move->SetStringField(TEXT("from"), Clip.bRootMotion ? TEXT("root motion") : (A.bFitted ? TEXT("planted feet") : TEXT("given")));
	J->SetObjectField(TEXT("motion"), Move);
	if (!A.Ground.IsFlat())
	{
		J->SetArrayField(TEXT("groundAlong"), {MakeShared<FJsonValueNumber>(McpCharJson::RoundTo(A.Ground.Along.X, 0.001)), MakeShared<FJsonValueNumber>(McpCharJson::RoundTo(A.Ground.Along.Y, 0.001))});
	}
	J->SetArrayField(TEXT("points"), Rows);
	J->SetNumberField(TEXT("plantedSamples"), A.ContactSamples);
	J->SetNumberField(TEXT("skateSamples"), A.SkateSamples);
	J->SetBoolField(TEXT("pass"), A.bPass);
	if (A.ContactSamples == 0)
	{
		// Nothing to prove skate-free: say why rather than count it as skating. A clip made for stairs or a slope
		// carries its feet up or down the ground, so on flat ground they never come back to their rest height.
		J->SetStringField(TEXT("why"), A.Ground.IsFlat()
			? FString::Printf(TEXT("no contact point planted: none stayed within %.1f cm of its rest height on flat ground for %.2f s; a clip made for stairs or a slope is read with ground"), Options.Trigger.HeightOn, Options.Trigger.MinPlant)
			: FString::Printf(TEXT("no contact point planted: none stayed within %.1f cm of the ground given for %.2f s"), Options.Trigger.HeightOn, Options.Trigger.MinPlant));
	}
	A.Json = J;
	return A;
}
} // namespace McpLocomotion
