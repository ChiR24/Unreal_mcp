// Copyright (c) 2025 EngineWire Contributors
//
// compile_ragdoll's stage 4b: joint limits that admit the clips the ragdoll must play. The anatomical ranges of stage 4
// are centred on the reference pose, which is not the anatomical position (a T or A pose holds the arms out, and a
// skeleton with no radius carries the forearm's pronation as the wrist's twist), so a clip's ordinary pose can sit far
// past them, and a hard limit then holds a physics-driven body away from its animation. Each joint's relative
// rotation is read at every key of every clip as twist and the swing's two angles (SwingTwist); per axis the range
// becomes the hull of the anatomical one and the clips' angles widened by the margin, its frame turned to the hull's
// middle; the swing's two halves are then scaled together until every key lies inside the ellipse Chaos limits the
// swing to, and the whole is repeated on the re-centred frame until every key is inside (at most four rounds). A range
// only grows: the anatomy is the floor, the clips widen it (data-driven joint limits, in the spirit of pose-conditioned
// limits learned from motion, Akhter and Black 2015). The capsules are posed at every key too: a pair that comes within the
// clearance in a clip the ragdoll must play is kept from colliding, as a pair touching at rest is (the clip puts them
// there, so a collision would only push a driven body off it).

#include "Ragdoll/McpRagdoll.h"
#include "Ragdoll/McpRagdollProof.h"
#include "McpCharJson.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace McpRagdoll
{
namespace
{
// Twist, swing 1 and swing 2 of the joint at a key.
FVector3d AnglesAt(const FJoint& J, const FTransform& Child, const FTransform& Parent)
{
	return SwingTwist((Parent.GetRotation() * J.ParentFrame.GetRotation()).Inverse() * (Child.GetRotation() * J.ChildFrame.GetRotation()));
}

// How far past its halves a key's angles are, degrees: per axis, and the swing against its ellipse.
double Outside(const FJoint& J, const FVector3d& A)
{
	const double Ellipse = FMath::Sqrt(FMath::Square(A.Y / FMath::Max(J.Swing1, 1e-3)) + FMath::Square(A.Z / FMath::Max(J.Swing2, 1e-3)));
	const double SwingPast = Ellipse > 1.0 ? (Ellipse - 1.0) * FMath::Min(J.Swing1, J.Swing2) : 0.0;
	return FMath::Max(FMath::Max(0.0, FMath::Abs(A.X) - J.Twist), SwingPast);
}
} // namespace

void FitLimitsToClips(const McpAutoRig::FSkeleton& Skeleton, const FCompiled& Compiled, const TArray<TArray<TArray<FTransform>>>& Clips, double Margin, TArray<FJoint>& Joints, TArray<TSharedPtr<FJsonValue>>& Rows)
{
	constexpr double MaxHalf = 175.0; // Chaos limits a swing or twist to below 180
	for (FJoint& J : Joints)
	{
		const int32 C = Compiled.Bodies[J.Body].Bone, P = Compiled.Bodies[J.Parent].Bone;
		auto Each = [&](TFunctionRef<void(const FVector3d&)> Visit)
		{
			for (const TArray<TArray<FTransform>>& Keys : Clips)
			{
				for (const TArray<FTransform>& Pose : Keys)
				{
					if (Pose.IsValidIndex(C) && Pose.IsValidIndex(P)) Visit(AnglesAt(J, Pose[C], Pose[P]));
				}
			}
		};
		double Before = 0.0;
		Each([&](const FVector3d& A) { Before = FMath::Max(Before, Outside(J, A)); });
		if (Before <= 0.0) continue;
		const double Was[3] = {J.Twist, J.Swing1, J.Swing2};
		FQuat Turned = FQuat::Identity;
		double After = Before;
		for (int32 Round = 0; Round < 4 && After > 1e-3; ++Round)
		{
			// Per axis: the hull of the range and the keys' angles, widened by the margin.
			FVector3d Lo(-J.Twist, -J.Swing1, -J.Swing2), Hi(J.Twist, J.Swing1, J.Swing2);
			Each([&](const FVector3d& A)
			{
				Lo = Lo.ComponentMin(A - FVector3d(Margin));
				Hi = Hi.ComponentMax(A + FVector3d(Margin));
			});
			const FVector3d Mid = 0.5 * (Lo + Hi);
			J.Twist = FMath::Min(0.5 * (Hi.X - Lo.X), MaxHalf);
			J.Swing1 = FMath::Min(0.5 * (Hi.Y - Lo.Y), MaxHalf);
			J.Swing2 = FMath::Min(0.5 * (Hi.Z - Lo.Z), MaxHalf);
			// The parent's frame turned to the middle, in the order the centre of stage 4 is built (swing 1, swing 2, twist).
			const FQuat Shift = FQuat(FVector3d::ZAxisVector, FMath::DegreesToRadians(Mid.Y)) * FQuat(FVector3d::YAxisVector, FMath::DegreesToRadians(Mid.Z)) * FQuat(FVector3d::XAxisVector, FMath::DegreesToRadians(Mid.X));
			J.ParentFrame.SetRotation(J.ParentFrame.GetRotation() * Shift);
			Turned = Turned * Shift;
			// The swing's ellipse: both halves scaled until every key's swing is inside it, with the margin.
			double Scale = 1.0;
			Each([&](const FVector3d& A)
			{
				const double S1 = FMath::Abs(A.Y) + Margin, S2 = FMath::Abs(A.Z) + Margin;
				Scale = FMath::Max(Scale, FMath::Sqrt(FMath::Square(S1 / FMath::Max(J.Swing1, 1e-3)) + FMath::Square(S2 / FMath::Max(J.Swing2, 1e-3))));
			});
			J.Swing1 = FMath::Min(J.Swing1 * Scale, MaxHalf);
			J.Swing2 = FMath::Min(J.Swing2 * Scale, MaxHalf);
			After = 0.0;
			Each([&](const FVector3d& A) { After = FMath::Max(After, Outside(J, A)); });
		}
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("bone"), Skeleton.Bones[C].Name.ToString());
		Row->SetNumberField(TEXT("pastBefore"), McpCharJson::RoundTo(Before));
		Row->SetNumberField(TEXT("pastAfter"), McpCharJson::RoundTo(After));
		Row->SetNumberField(TEXT("turnedDeg"), McpCharJson::RoundTo(FMath::RadiansToDegrees(Turned.GetAngle())));
		Row->SetNumberField(TEXT("twist"), McpCharJson::RoundTo(J.Twist));
		Row->SetNumberField(TEXT("swing1"), McpCharJson::RoundTo(J.Swing1));
		Row->SetNumberField(TEXT("swing2"), McpCharJson::RoundTo(J.Swing2));
		Row->SetNumberField(TEXT("widenedDeg"), McpCharJson::RoundTo(FMath::Max3(J.Twist - Was[0], J.Swing1 - Was[1], J.Swing2 - Was[2])));
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
}
int32 KeepClipContactsApart(const McpAutoRig::FSkeleton& Skeleton, const TArray<TArray<TArray<FTransform>>>& Clips, double Clearance, FCompiled& Compiled)
{
	const int32 NB = Compiled.Bodies.Num();
	TSet<TPair<int32, int32>> Apart(Compiled.NoCollide);
	int32 Added = 0;
	for (const TArray<TArray<FTransform>>& Keys : Clips)
	{
		for (const TArray<FTransform>& Pose : Keys)
		{
			// Each capsule carried by its bone from the reference pose to the key's.
			TArray<FBody> Posed = Compiled.Bodies;
			for (FBody& B : Posed)
			{
				if (!Pose.IsValidIndex(B.Bone)) continue;
				const FTransform Delta = Skeleton.Bones[B.Bone].Component.Inverse() * Pose[B.Bone];
				B.Center = Delta.TransformPosition(B.Center);
				B.Axis = Delta.TransformVectorNoScale(B.Axis);
			}
			for (int32 A = 0; A < NB; ++A)
			{
				for (int32 B = A + 1; B < NB; ++B)
				{
					if (Posed[A].ParentBody == B || Posed[B].ParentBody == A || Apart.Contains({A, B})) continue;
					if (CapsuleGap(Posed[A], Posed[B]) < Clearance)
					{
						Apart.Add({A, B});
						Compiled.NoCollide.Add({A, B});
						++Added;
					}
				}
			}
		}
	}
	return Added;
}
} // namespace McpRagdoll
