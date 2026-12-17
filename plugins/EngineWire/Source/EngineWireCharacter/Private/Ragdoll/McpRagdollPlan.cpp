// Copyright (c) 2025 EngineWire Contributors
//
// compile_ragdoll's stages 3 to 5 after the fit: the masses, the joints and the physical animation profiles, with the
// solver iterations a body tree needs and the hit table.

#include "Ragdoll/McpRagdoll.h"
#include "Locomotion/McpLocomotion.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#if MCP_HAS_PHYSICAL_ANIMATION_DRIVE_SCALE
#include "Chaos/ChaosConstraintSettings.h"
#endif

namespace McpRagdoll
{
using namespace McpAutoRig;

int32 TreeDiameter(int32 N, const TArray<TPair<int32, int32>>& Edges)
{
	TArray<TArray<int32>> Next;
	Next.SetNum(N);
	for (const TPair<int32, int32>& E : Edges)
	{
		if (!Next.IsValidIndex(E.Key) || !Next.IsValidIndex(E.Value) || E.Key == E.Value) continue;
		Next[E.Key].Add(E.Value);
		Next[E.Value].Add(E.Key);
	}
	// Breadth-first from a node to its farthest, then from that one: the second distance is its tree's diameter.
	TArray<int32> Depth;
	auto Farthest = [&](int32 From, int32& OutFar) -> int32
	{
		Depth.Init(INDEX_NONE, N);
		TArray<int32> Queue = {From};
		Depth[From] = 0;
		OutFar = From;
		for (int32 Q = 0; Q < Queue.Num(); ++Q)
		{
			const int32 At = Queue[Q];
			if (Depth[At] > Depth[OutFar]) OutFar = At;
			for (int32 To : Next[At])
			{
				if (Depth[To] != INDEX_NONE) continue;
				Depth[To] = Depth[At] + 1;
				Queue.Add(To);
			}
		}
		return Depth[OutFar];
	};
	TArray<bool> Seen;
	Seen.Init(false, N);
	int32 Diameter = 0;
	for (int32 Start = 0; Start < N; ++Start)
	{
		if (Seen[Start]) continue;
		int32 End = Start, Other = Start;
		Farthest(Start, End);
		for (int32 K = 0; K < N; ++K) Seen[K] |= Depth[K] != INDEX_NONE;
		Diameter = FMath::Max(Diameter, Farthest(End, Other));
	}
	return Diameter;
}

int32 PositionIterationsFor(int32 Diameter, double Residual)
{
	if (Diameter <= 0) return 8;
	const double Rho = FMath::Square(FMath::Cos(PI / (Diameter + 1.0)));
	const double K = FMath::Loge(FMath::Clamp(Residual, 1e-6, 0.999)) / FMath::Loge(Rho);
	return FMath::Clamp(FMath::CeilToInt(K), 8, 255);
}

void AllocateMass(FCompiled& Compiled, double TotalMass, double MaxRatio)
{
	// Dempster's segment fractions of body mass (Winter, Biomechanics and Motor Control of Human Movement, table 4.1).
	static const TMap<FString, double> Fraction = {
		{TEXT("hand"), 0.006}, {TEXT("forearm"), 0.016}, {TEXT("upperarm"), 0.028}, {TEXT("foot"), 0.0145}, {TEXT("shank"), 0.0465},
		{TEXT("thigh"), 0.100}, {TEXT("thorax"), 0.216}, {TEXT("abdomen"), 0.139}, {TEXT("pelvis"), 0.142}, {TEXT("head"), 0.081}};
	// Groups that share one fraction: the hand with its fingers, the foot with its toes, the head with its neck, the
	// thorax with the shoulders. A group is its segment and its side (a limb's -1 or +1, 0 on the midline), held as two
	// fields: each side's limb takes its segment's whole fraction, shared among its bodies by volume.
	using FGroup = TPair<FString, int32>;
	auto Group = [](const FBody& B) -> FGroup
	{
		if (B.Class == TEXT("finger")) return FGroup(TEXT("hand"), B.Side);
		if (B.Class == TEXT("toe")) return FGroup(TEXT("foot"), B.Side);
		if (B.Class == TEXT("neck") || B.Class == TEXT("head")) return FGroup(TEXT("head"), 0);
		if (B.Class == TEXT("clavicle") || B.Class == TEXT("thorax")) return FGroup(TEXT("thorax"), 0);
		if (B.Class == TEXT("pelvis") || B.Class == TEXT("abdomen")) return FGroup(B.Class, 0);
		return FGroup(B.Class, B.Side);
	};
	TMap<FGroup, double> GroupVolume;
	for (const FBody& B : Compiled.Bodies) GroupVolume.FindOrAdd(Group(B)) += B.Volume();
	for (FBody& B : Compiled.Bodies)
	{
		const FGroup G = Group(B);
		const double* F = Fraction.Find(G.Key);
		// Tails and other chains have no fraction: water's density, 1 g per cm3.
		B.Mass = F ? *F * TotalMass * B.Volume() / FMath::Max(GroupVolume[G], 1e-9) : B.Volume() / 1000.0;
	}
	auto Rescale = [&]()
	{
		double Sum = 0.0;
		for (const FBody& B : Compiled.Bodies) Sum += B.Mass;
		for (FBody& B : Compiled.Bodies) B.Mass *= TotalMass / FMath::Max(Sum, 1e-9);
	};
	Rescale();
	for (int32 Pass = 0; Pass < 20; ++Pass)
	{
		bool bChanged = false;
		for (FBody& B : Compiled.Bodies)
		{
			if (B.ParentBody == INDEX_NONE) continue;
			FBody& P = Compiled.Bodies[B.ParentBody];
			if (P.Mass > MaxRatio * B.Mass * (1.0 + 1e-9))
			{
				B.Mass = P.Mass / MaxRatio;
				bChanged = true;
			}
			else if (B.Mass > MaxRatio * P.Mass * (1.0 + 1e-9))
			{
				P.Mass = B.Mass / MaxRatio;
				bChanged = true;
			}
		}
		if (!bChanged) break;
		Rescale();
	}
}

TArray<FJoint> PlanJoints(const FSkeleton& Skeleton, const FCompiled& Compiled)
{
	TArray<FJoint> Out;
	FAnatomy Anatomy;
	Anatomy.Forward = Compiled.Forward;
	Anatomy.Lateral = Compiled.Lateral;
	Anatomy.Up = Compiled.Up;
	Anatomy.bQuadruped = Compiled.bQuadruped;
	for (int32 K = 0; K < Compiled.Bodies.Num(); ++K)
	{
		const FBody& B = Compiled.Bodies[K];
		if (B.ParentBody == INDEX_NONE) continue;
		const FBody& P = Compiled.Bodies[B.ParentBody];
		FJoint J;
		J.Body = K;
		J.Parent = B.ParentBody;
		J.Range = RangeFor(B.Class, Compiled.bQuadruped);
		const FTransform ChildBone = Skeleton.Bones[B.Bone].Component;
		const FTransform ParentBone = Skeleton.Bones[P.Bone].Component;
		const FVector3d At = ChildBone.GetLocation();
		const FQuat ChildRot = FlexFrame(Anatomy, B.Class, B.Axis);
		const FVector3d X = ChildRot.GetAxisX(), Y = ChildRot.GetAxisY(), Z = ChildRot.GetAxisZ();
		// Centre each range: the parent's frame is the child's turned to the middle of the range.
		const double F = 0.5 * (J.Range.FlexMin + J.Range.FlexMax), A = 0.5 * (J.Range.AbductMin + J.Range.AbductMax), T = 0.5 * (J.Range.TwistMin + J.Range.TwistMax);
		const FQuat Centre = FQuat(Z, FMath::DegreesToRadians(F)) * FQuat(Y, FMath::DegreesToRadians(A)) * FQuat(X, FMath::DegreesToRadians(T));
		const FQuat ParentRot = Centre * ChildRot;
		J.ChildFrame = FTransform(ChildRot, At).GetRelativeTransform(ChildBone);
		J.ParentFrame = FTransform(ParentRot, At).GetRelativeTransform(ParentBone);
		J.ChildFrame.SetScale3D(FVector3d::OneVector);
		J.ParentFrame.SetScale3D(FVector3d::OneVector);
		J.Swing1 = 0.5 * (J.Range.FlexMax - J.Range.FlexMin);
		J.Swing2 = 0.5 * (J.Range.AbductMax - J.Range.AbductMin);
		J.Twist = 0.5 * (J.Range.TwistMax - J.Range.TwistMin);
		Out.Add(J);
	}
	return Out;
}

FDriveScale EngineDriveScale()
{
	FDriveScale S;
#if MCP_HAS_PHYSICAL_ANIMATION_DRIVE_SCALE
	S.AngularStiffness = Chaos::ConstraintSettings::AngularDriveStiffnessScale();
	S.AngularDamping = Chaos::ConstraintSettings::AngularDriveDampingScale();
	S.LinearStiffness = Chaos::ConstraintSettings::LinearDriveStiffnessScale();
	S.LinearDamping = Chaos::ConstraintSettings::LinearDriveDampingScale();
#endif
	return S;
}

TArray<FProfile> PlanProfiles(double Dt)
{
	TArray<FProfile> Out;
	// The component scales what it is given, so the spring that reaches the solver is the designed one only when it is
	// written divided by those scales.
	const FDriveScale Scale = EngineDriveScale();
	const TPair<const TCHAR*, double> Asked[3] = {{TEXT("CombatStiff"), 6.0}, {TEXT("HitReactMedium"), 2.5}, {TEXT("LimpRagdoll"), 0.6}};
	for (const TPair<const TCHAR*, double>& A : Asked)
	{
		FProfile P;
		P.Name = A.Key;
		P.Frequency = A.Value;
		P.Damping = 1.0;
		// A tenth inside the bound, so a step at the bound's edge does not ring.
		P.Used = FMath::Min(A.Value, 0.9 * McpLocomotion::JuryBoundHz(P.Damping, Dt));
		const double W = 2.0 * PI * P.Used;
		P.OrientationStrength = W * W / Scale.AngularStiffness;
		P.AngularVelocityStrength = 2.0 * P.Damping * W / Scale.AngularDamping;
		// Only the stiff profile holds positions too (a combat stance keeps its body where the animation puts it).
		if (P.Name == TEXT("CombatStiff"))
		{
			P.PositionStrength = W * W / Scale.LinearStiffness;
			P.VelocityStrength = 2.0 * P.Damping * W / Scale.LinearDamping;
		}
		Out.Add(P);
	}
	return Out;
}

TArray<TSharedPtr<FJsonValue>> HitTable(const FCompiled& Compiled, double Speed)
{
	TArray<TSharedPtr<FJsonValue>> Rows;
	const TPair<const TCHAR*, FVector3d> Directions[6] = {
		{TEXT("front"), Compiled.Forward}, {TEXT("back"), -Compiled.Forward}, {TEXT("left"), Compiled.Lateral},
		{TEXT("right"), -Compiled.Lateral}, {TEXT("above"), Compiled.Up}, {TEXT("below"), -Compiled.Up}};
	TArray<TPair<const TCHAR*, TArray<FString>>> Zones;
	Zones.Add({TEXT("upper"), TArray<FString>{TEXT("head"), TEXT("thorax"), TEXT("neck")}});
	Zones.Add({TEXT("middle"), TArray<FString>{TEXT("abdomen"), TEXT("pelvis")}});
	Zones.Add({TEXT("lower"), TArray<FString>{TEXT("thigh"), TEXT("shank")}});
	for (const TPair<const TCHAR*, FVector3d>& D : Directions)
	{
		for (const TPair<const TCHAR*, TArray<FString>>& Z : Zones)
		{
			// The body of the zone that faces the hit: farthest out towards where it comes from.
			int32 Best = INDEX_NONE;
			double BestAlong = -1e300;
			for (int32 K = 0; K < Compiled.Bodies.Num(); ++K)
			{
				if (!Z.Value.Contains(Compiled.Bodies[K].Class)) continue;
				const double Along = (Compiled.Bodies[K].Center | D.Value) + Compiled.Bodies[K].Radius;
				if (Along > BestAlong)
				{
					BestAlong = Along;
					Best = K;
				}
			}
			if (Best == INDEX_NONE) continue;
			TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("from"), D.Key);
			Row->SetStringField(TEXT("zone"), Z.Key);
			Row->SetNumberField(TEXT("bodyIndex"), Best);
			const FVector3d Impulse = -D.Value * (Compiled.Bodies[Best].Mass * Speed);
			TSharedPtr<FJsonObject> I = MakeShared<FJsonObject>();
			I->SetNumberField(TEXT("x"), Impulse.X);
			I->SetNumberField(TEXT("y"), Impulse.Y);
			I->SetNumberField(TEXT("z"), Impulse.Z);
			Row->SetObjectField(TEXT("impulse"), I);
			Rows.Add(MakeShared<FJsonValueObject>(Row));
		}
	}
	return Rows;
}

TArray<TPair<int32, int32>> Interpenetrating(const FCompiled& Compiled, double Depth)
{
	TArray<TPair<int32, int32>> Out;
	for (int32 A = 0; A < Compiled.Bodies.Num(); ++A)
	{
		for (int32 B = A + 1; B < Compiled.Bodies.Num(); ++B)
		{
			if (Compiled.Bodies[A].ParentBody == B || Compiled.Bodies[B].ParentBody == A) continue;
			if (Compiled.NoCollide.Contains(TPair<int32, int32>(A, B))) continue;
			if (CapsuleGap(Compiled.Bodies[A], Compiled.Bodies[B]) < -Depth) Out.Add({A, B});
		}
	}
	return Out;
}
} // namespace McpRagdoll
