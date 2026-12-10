// Copyright (c) 2025 EngineWire Contributors
//
// compile_ragdoll's stages 1 and 2: the bodies, one capsule per classed bone fitted to the skin it moves.

#include "Ragdoll/McpRagdoll.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace McpRagdoll
{
using namespace McpAutoRig;

namespace
{
// Jacobi eigen-decomposition of a symmetric 3x3 matrix: eigenvalues in D, eigenvectors as the columns of V.
void Jacobi3(double A[3][3], double D[3], double V[3][3])
{
	for (int32 I = 0; I < 3; ++I)
	{
		for (int32 J = 0; J < 3; ++J) V[I][J] = I == J ? 1.0 : 0.0;
	}
	for (int32 Sweep = 0; Sweep < 50; ++Sweep)
	{
		const double Off = FMath::Abs(A[0][1]) + FMath::Abs(A[0][2]) + FMath::Abs(A[1][2]);
		if (Off < 1e-15) break;
		for (int32 P = 0; P < 2; ++P)
		{
			for (int32 Q = P + 1; Q < 3; ++Q)
			{
				if (FMath::Abs(A[P][Q]) < 1e-300) continue;
				const double Theta = (A[Q][Q] - A[P][P]) / (2.0 * A[P][Q]);
				const double T = (Theta >= 0 ? 1.0 : -1.0) / (FMath::Abs(Theta) + FMath::Sqrt(Theta * Theta + 1.0));
				const double C = 1.0 / FMath::Sqrt(T * T + 1.0), S = T * C;
				for (int32 K = 0; K < 3; ++K)
				{
					const double Akp = A[K][P], Akq = A[K][Q];
					A[K][P] = C * Akp - S * Akq;
					A[K][Q] = S * Akp + C * Akq;
				}
				for (int32 K = 0; K < 3; ++K)
				{
					const double Apk = A[P][K], Aqk = A[Q][K];
					A[P][K] = C * Apk - S * Aqk;
					A[Q][K] = S * Apk + C * Aqk;
				}
				for (int32 K = 0; K < 3; ++K)
				{
					const double Vkp = V[K][P], Vkq = V[K][Q];
					V[K][P] = C * Vkp - S * Vkq;
					V[K][Q] = S * Vkp + C * Vkq;
				}
			}
		}
	}
	for (int32 I = 0; I < 3; ++I) D[I] = A[I][I];
}

double WeightedQuantile(TArray<TPair<double, double>>& ValueWeight, double Q)
{
	if (ValueWeight.Num() == 0) return 0.0;
	ValueWeight.Sort([](const TPair<double, double>& A, const TPair<double, double>& B) { return A.Key < B.Key; });
	double Total = 0.0;
	for (const TPair<double, double>& V : ValueWeight) Total += V.Value;
	double Acc = 0.0;
	for (const TPair<double, double>& V : ValueWeight)
	{
		Acc += V.Value;
		if (Acc >= Q * Total) return V.Key;
	}
	return ValueWeight.Last().Key;
}
} // namespace

bool FitBodies(const FSurface& Surface, const FSkeleton& Skeleton, const TArray<TArray<FInfluence>>& Weights, const FFitOptions& Options, FCompiled& Out, FString& OutError)
{
	const int32 NB = Skeleton.Bones.Num();
	FAnatomy Anatomy;
	if (!ClassifyAnatomy(Surface, Skeleton, Anatomy, OutError)) return false;
	TArray<FString> ClassOf = Anatomy.ClassOf;
	const TArray<int32>& SideOf = Anatomy.SideOf;
	// Fingers ride their hand unless asked for. A biped's toes ride its foot: Dempster's foot segment holds them, and a
	// toe body, a tenth of a kilogram between the floor and a leg's weight, gives way at its joint under any fall (the
	// Gauss-Seidel solve shares the error by mass, and the leg wins). A four-legged body stands on its toes, so they keep
	// bodies: riding the foot, they leave the hock to land the weight and it bends past its extension. A chain the classification left over that hangs from a limb (twist and
	// corrective helpers on an upper arm or thigh) rides that limb: only a chain off the trunk or head is a tail.
	static const TSet<FString> Limb = {TEXT("clavicle"), TEXT("upperarm"), TEXT("forearm"), TEXT("hand"), TEXT("finger"), TEXT("thigh"), TEXT("shank"), TEXT("foot"), TEXT("toe")};
	const bool bToes = Options.Toes < 0 ? Anatomy.bQuadruped : Options.Toes > 0;
	TArray<bool> bHelper;
	bHelper.Init(false, NB);
	for (int32 I = 0; I < NB; ++I)
	{
		if (ClassOf[I] != TEXT("tail")) continue;
		int32 P = Skeleton.Bones[I].Parent;
		while (P != INDEX_NONE && (ClassOf[P] == TEXT("tail") || ClassOf[P].IsEmpty())) P = Skeleton.Bones[P].Parent;
		bHelper[I] = P != INDEX_NONE && Limb.Contains(ClassOf[P]);
	}
	for (int32 I = 0; I < NB; ++I)
	{
		if (bHelper[I] || (ClassOf[I] == TEXT("finger") && !Options.bFingers) || (ClassOf[I] == TEXT("toe") && !bToes)) ClassOf[I].Reset();
	}
	Out.Forward = Anatomy.Forward;
	Out.Lateral = Anatomy.Lateral;
	Out.Up = Anatomy.Up;
	Out.bQuadruped = Anatomy.bQuadruped;
	// Each bone's body: itself when it has a class, else its nearest ancestor that has one (twist and helper bones).
	TArray<int32> BodyBone;
	BodyBone.Init(INDEX_NONE, NB);
	for (int32 I = 0; I < NB; ++I)
	{
		int32 B = I;
		while (B != INDEX_NONE && ClassOf[B].IsEmpty()) B = Skeleton.Bones[B].Parent;
		BodyBone[I] = B;
	}
	TMap<int32, int32> BodyIndex;
	for (int32 I = 0; I < NB; ++I)
	{
		if (ClassOf[I].IsEmpty()) continue;
		FBody Body;
		Body.Bone = I;
		Body.Class = ClassOf[I];
		Body.Side = SideOf[I];
		BodyIndex.Add(I, Out.Bodies.Add(Body));
	}
	for (FBody& Body : Out.Bodies)
	{
		const int32 P = Skeleton.Bones[Body.Bone].Parent;
		const int32 PB = P == INDEX_NONE ? INDEX_NONE : BodyBone[P];
		Body.ParentBody = PB == INDEX_NONE ? INDEX_NONE : BodyIndex[PB];
	}
	// Each vertex's weight per body.
	TArray<TArray<TPair<int32, double>>> Samples;
	Samples.SetNum(Out.Bodies.Num());
	for (int32 V = 0; V < Surface.Positions.Num(); ++V)
	{
		TMap<int32, double> Per;
		for (const FInfluence& I : Weights[V])
		{
			const int32 B = BodyBone[I.Bone];
			if (B != INDEX_NONE) Per.FindOrAdd(BodyIndex[B]) += I.Weight;
		}
		for (const TPair<int32, double>& P : Per)
		{
			if (P.Value >= Options.MinWeight) Samples[P.Key].Add({V, P.Value});
		}
	}
	for (int32 K = 0; K < Out.Bodies.Num(); ++K)
	{
		FBody& Body = Out.Bodies[K];
		const FVector3d Joint = Skeleton.Bones[Body.Bone].Component.GetLocation();
		// The bone's own direction: to its child in the body tree, else from its parent.
		FVector3d Dir = FVector3d::ZeroVector;
		for (const FBody& Other : Out.Bodies)
		{
			if (Other.ParentBody == K && Other.Class != TEXT("clavicle") && Other.Class != TEXT("thigh") && Other.Class != TEXT("finger"))
			{
				Dir = Skeleton.Bones[Other.Bone].Component.GetLocation() - Joint;
				break;
			}
		}
		if (Dir.IsNearlyZero() && Body.ParentBody != INDEX_NONE) Dir = Joint - Skeleton.Bones[Out.Bodies[Body.ParentBody].Bone].Component.GetLocation();
		Dir = Dir.GetSafeNormal();
		const TArray<TPair<int32, double>>& S = Samples[K];
		Body.Samples = S.Num();
		if (S.Num() < 8)
		{
			Out.Notes.Add(FString::Printf(TEXT("%s: %d vertices move with it, too few to fit; a slim capsule along the bone"), *Skeleton.Bones[Body.Bone].Name.ToString(), S.Num()));
			Body.Axis = Dir.IsNearlyZero() ? FVector3d::ZAxisVector : Dir;
			Body.Radius = Body.Radius0 = Body.Radius1 = Body.FittedRadius = 1.0;
			Body.Length = 2.0;
			Body.Center = Joint + Body.Axis;
			continue;
		}
		double W = 0.0;
		FVector3d Mean = FVector3d::ZeroVector;
		for (const TPair<int32, double>& P : S)
		{
			Mean += Surface.Positions[P.Key] * P.Value;
			W += P.Value;
		}
		Mean /= W;
		double C[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
		for (const TPair<int32, double>& P : S)
		{
			const FVector3d X = Surface.Positions[P.Key] - Mean;
			for (int32 I = 0; I < 3; ++I)
			{
				for (int32 J = 0; J < 3; ++J) C[I][J] += P.Value * X[I] * X[J] / W;
			}
		}
		double D[3], V[3][3];
		Jacobi3(C, D, V);
		const int32 Major = D[0] >= D[1] && D[0] >= D[2] ? 0 : (D[1] >= D[2] ? 1 : 2);
		FVector3d Axis(V[0][Major], V[1][Major], V[2][Major]);
		Axis = Axis.GetSafeNormal();
		if (!Dir.IsNearlyZero() && (Axis | Dir) < 0.0) Axis = -Axis;
		TArray<TPair<double, double>> Along, Around;
		TArray<FVector2d> TR;
		TArray<double> TW;
		for (const TPair<int32, double>& P : S)
		{
			const FVector3d X = Surface.Positions[P.Key] - Mean;
			const double T = X | Axis;
			const double R = (X - T * Axis).Size();
			Along.Add({T, P.Value});
			Around.Add({R, P.Value});
			TR.Add(FVector2d(T, R));
			TW.Add(P.Value);
		}
		const double Lo = WeightedQuantile(Along, Options.ExtentQuantile), Hi = WeightedQuantile(Along, 1.0 - Options.ExtentQuantile);
		double Radius = FMath::Max(WeightedQuantile(Around, Options.RadiusQuantile), 0.25);
		Radius = FMath::Min(Radius, 0.5 * FMath::Max(Hi - Lo, 0.5));
		Body.Axis = Axis;
		Body.Center = Mean + Axis * (0.5 * (Lo + Hi));
		Body.Radius = Body.FittedRadius = Radius;
		Body.Length = FMath::Max(0.0, (Hi - Lo) - 2.0 * Radius);
		// The taper: radius = a + b t, weighted least squares.
		double Sw = 0, St = 0, Sr = 0, Stt = 0, Str = 0;
		for (int32 I = 0; I < TR.Num(); ++I)
		{
			Sw += TW[I];
			St += TW[I] * TR[I].X;
			Sr += TW[I] * TR[I].Y;
			Stt += TW[I] * TR[I].X * TR[I].X;
			Str += TW[I] * TR[I].X * TR[I].Y;
		}
		const double Den = Sw * Stt - St * St;
		const double Bt = FMath::Abs(Den) > 1e-12 ? (Sw * Str - St * Sr) / Den : 0.0;
		const double At = (Sr - Bt * St) / FMath::Max(Sw, 1e-12);
		Body.Radius0 = FMath::Max(0.2 * Radius, At + Bt * Lo);
		Body.Radius1 = FMath::Max(0.2 * Radius, At + Bt * Hi);
	}
	// A mesh whose skin does not move most of its bones (a placeholder, or a skeleton bound to another mesh) has no
	// bodies to fit.
	int32 Fitted = 0;
	for (const FBody& Body : Out.Bodies) Fitted += Body.Samples >= 8;
	if (2 * Fitted < Out.Bodies.Num())
	{
		OutError = FString::Printf(TEXT("The skin moves only %d of the %d body bones with at least %.2f weight on 8 vertices: there is no body to fit capsules to (a placeholder mesh, or weights on other bones)."), Fitted, Out.Bodies.Num(), Options.MinWeight);
		return false;
	}
	// Siblings (sharing a parent body) shrink to the clearance; other bodies that touch at rest do not collide.
	for (int32 Pass = 0; Pass < 4; ++Pass)
	{
		for (int32 A = 0; A < Out.Bodies.Num(); ++A)
		{
			for (int32 B = A + 1; B < Out.Bodies.Num(); ++B)
			{
				FBody& X = Out.Bodies[A];
				FBody& Y = Out.Bodies[B];
				if (X.ParentBody != Y.ParentBody || X.ParentBody == INDEX_NONE) continue;
				const double Need = Options.Clearance - CapsuleGap(X, Y);
				if (Need <= 0.0) continue;
				const double Sum = X.Radius + Y.Radius;
				X.Radius = FMath::Max(Options.MinRadiusShare * X.FittedRadius, X.Radius - Need * X.Radius / Sum);
				Y.Radius = FMath::Max(Options.MinRadiusShare * Y.FittedRadius, Y.Radius - Need * Y.Radius / Sum);
			}
		}
	}
	for (int32 A = 0; A < Out.Bodies.Num(); ++A)
	{
		for (int32 B = A + 1; B < Out.Bodies.Num(); ++B)
		{
			const FBody& X = Out.Bodies[A];
			const FBody& Y = Out.Bodies[B];
			if (X.ParentBody == B || Y.ParentBody == A) continue; // joined: the constraint keeps them apart
			if (CapsuleGap(X, Y) < Options.Clearance) Out.NoCollide.Add({A, B});
		}
	}
	return true;
}
} // namespace McpRagdoll
