// Copyright (c) 2025 EngineWire Contributors
//
// One prove_ragdoll scenario: the mesh with its physics asset in a headless preview world (FPreviewScene with its own
// Chaos scene) on a floor, placed as the scenario says, hit on its first step and stepped at a fixed rate. Read every
// step: a NaN or the kinetic energy against the energy put in (the fall's potential energy plus the hit's), how far a
// joint's two frames come apart, how far a hinge bends past its anatomical extension, and how far a joint is past its
// limits. At the end: two joints in a row of one chain folded past their limits (an accordion), a limb pinned under the
// trunk, and how the body lies, rolled out of a lie the get-up table meets with a roll first (McpRagdollGetUp).

#include "Ragdoll/McpRagdollProof.h"
#include "McpCharJson.h"

#include "Components/BoxComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/CollisionProfile.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "PhysicsEngine/ConstraintInstance.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace McpRagdoll
{
using namespace McpAutoRig;

FBodyInstance* FSimBody::At(int32 K) const
{
	return Comp && Comp->Bodies.IsValidIndex(K) ? Comp->Bodies[K] : nullptr;
}

bool RunScenario(const FProofInput& In, const TArray<FAssetBody>& Bodies, const TArray<FJointRead>& Joints, const FTrunk& Trunk, int32 Iterations,
	const FScenario& S, TSharedPtr<FJsonObject>& Row, FScenarioTally& Tally, FString& OutError)
{
	const UPhysicsAsset& Asset = *In.Asset;
	const int32 NB = Bodies.Num();
	const FQuat Turn = S.bOnFront ? FQuat::FindBetweenNormals(Trunk.Belly, -FVector3d::ZAxisVector) : FQuat::Identity;
	double Lowest = 1e300;
	for (const FAssetBody& B : Bodies)
	{
		for (const FShape& Sh : B.Shapes) Lowest = FMath::Min3(Lowest, Turn.RotateVector(Sh.A).Z - Sh.Radius, Turn.RotateVector(Sh.B).Z - Sh.Radius);
	}
	if (Lowest > 1e299) Lowest = 0.0;
	const FTransform Placement(Turn, FVector3d(0.0, 0.0, S.Lift - Lowest));
	FPreviewScene Scene(FPreviewScene::ConstructionValues().SetCreatePhysicsScene(true).ShouldSimulatePhysics(true).AllowAudioPlayback(false));
	UWorld* World = Scene.GetWorld();
	UBoxComponent* Floor = NewObject<UBoxComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Floor->SetBoxExtent(FVector(50000.0, 50000.0, 100.0));
	Floor->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	Floor->SetMobility(EComponentMobility::Static);
	Scene.AddComponent(Floor, FTransform(FVector(0.0, 0.0, -100.0)));
	USkeletalMeshComponent* Comp = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Comp->SetSkeletalMesh(In.Mesh);
	Comp->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	Comp->SetCollisionObjectType(ECC_PhysicsBody);
	Comp->SetCollisionResponseToAllChannels(ECR_Block);
	Scene.AddComponent(Comp, Placement);
	Comp->SetPhysicsAsset(In.Asset, true);
#if MCP_HAS_BODY_ITERATION_OVERRIDE
	for (FBodyInstance* BI : Comp->Bodies)
	{
		if (!BI) continue;
		BI->SetOverrideIterationCounts(true);
		BI->SetPositionSolverIterationCount(static_cast<uint8>(Iterations));
	}
#endif
	Comp->SetAllBodiesSimulatePhysics(true);
	Comp->SetSimulatePhysics(true);
	Comp->WakeAllRigidBodies();
	if (Comp->Bodies.Num() != NB)
	{
		OutError = FString::Printf(TEXT("the preview world made %d of %s's %d bodies"), Comp->Bodies.Num(), *Asset.GetName(), NB);
		Scene.RemoveComponent(Comp);
		Scene.RemoveComponent(Floor);
		return false;
	}
	auto BodyAt = [Comp](int32 K) -> FBodyInstance* { return Comp->Bodies.IsValidIndex(K) ? Comp->Bodies[K] : nullptr; };
	// Energy in: the potential energy above the floor (g = 980 cm/s2) and what the hit gives.
	double EnergyIn = 0.0, MassSum = 0.0;
	for (int32 K = 0; K < NB; ++K)
	{
		if (FBodyInstance* BI = BodyAt(K))
		{
			const double M = BI->GetBodyMass();
			MassSum += M;
			EnergyIn += M * StandardGravity * FMath::Max(0.0, BI->GetCOMPosition().Z);
		}
	}
	int32 HitBody = INDEX_NONE;
	FVector3d Impulse = FVector3d::ZeroVector;
	if (!S.HitFrom.IsNearlyZero())
	{
		const FVector3d From = Turn.RotateVector(S.HitFrom);
		double Out = -1e300;
		TArray<FString> Zone;
		FString(S.Zone).ParseIntoArrayWS(Zone);
		for (int32 K = 0; K < NB; ++K)
		{
			const int32 Bone = Bodies[K].BoneIndex;
			if (Bone == INDEX_NONE || !Zone.Contains(In.Anatomy.ClassOf.IsValidIndex(Bone) ? In.Anatomy.ClassOf[Bone] : FString())) continue;
			const double Along = Placement.TransformPosition(In.Skeleton.Bones[Bone].Component.GetLocation()) | From;
			if (Along > Out)
			{
				Out = Along;
				HitBody = K;
			}
		}
		if (FBodyInstance* BI = BodyAt(HitBody))
		{
			Impulse = -From * (BI->GetBodyMass() * In.Speed);
			EnergyIn += Impulse.SizeSquared() / (2.0 * FMath::Max(BI->GetBodyMass(), 1e-6));
		}
	}
	const int32 Steps = FMath::Max(1, FMath::RoundToInt(In.Seconds / In.Dt));
	double MaxKE = 0.0, MaxApart = 0.0, WorstHinge = 0.0, WorstPast = 0.0;
	bool bNaN = false;
	FName ApartJoint, HingeJoint, PastJoint;
	const TCHAR* PastAxis = TEXT("");
	for (int32 Step = 0; Step < Steps && !bNaN; ++Step)
	{
		if (Step == 0 && HitBody != INDEX_NONE) BodyAt(HitBody)->AddImpulse(Impulse, false);
		World->Tick(LEVELTICK_All, In.Dt);
		++GFrameCounter;
		double KE = 0.0;
		for (int32 K = 0; K < NB; ++K)
		{
			FBodyInstance* BI = BodyAt(K);
			if (!BI) continue;
			const FTransform T = BI->GetUnrealWorldTransform();
			if (T.ContainsNaN())
			{
				bNaN = true;
				break;
			}
			const FVector3d V = BI->GetUnrealWorldVelocity();
			const FVector3d W = T.GetRotation().UnrotateVector(BI->GetUnrealWorldAngularVelocityInRadians());
			const FVector3d I = BI->GetBodyInertiaTensor();
			KE += 0.5 * BI->GetBodyMass() * V.SizeSquared() + 0.5 * (I.X * W.X * W.X + I.Y * W.Y * W.Y + I.Z * W.Z * W.Z);
		}
		if (!FMath::IsFinite(KE)) bNaN = true;
		MaxKE = FMath::Max(MaxKE, KE);
		for (const FJointRead& J : Joints)
		{
			FBodyInstance* C = BodyAt(J.Child);
			FBodyInstance* P = BodyAt(J.Parent);
			if (!C || !P) continue;
			const FTransform CT = C->GetUnrealWorldTransform(), PT = P->GetUnrealWorldTransform();
			const double Apart = FVector3d::Dist(CT.TransformPosition(J.Frame1.GetLocation()), PT.TransformPosition(J.Frame2.GetLocation()));
			if (Apart > MaxApart)
			{
				MaxApart = Apart;
				ApartJoint = Bodies[J.Child].Bone;
			}
			const TCHAR* Axis = nullptr;
			const double Past = PastLimits(*J.Instance, (PT.GetRotation() * J.Frame2.GetRotation()).Inverse() * (CT.GetRotation() * J.Frame1.GetRotation()), &Axis);
			if (Past > WorstPast)
			{
				WorstPast = Past;
				PastAxis = Axis;
				PastJoint = Bodies[J.Child].Bone;
			}
			if (J.bHinge)
			{
				// Flexion now: the bend from the parent segment to the child's about the anatomical flexion axis
				// (carried by the parent), less the bend at rest. A twist of either segment about its own length
				// does not change it.
				const FVector3d Dp = PT.GetRotation().RotateVector(J.ParentDirInParent);
				const FVector3d Dc = CT.GetRotation().RotateVector(J.ChildDirInChild);
				const FVector3d Z = PT.GetRotation().RotateVector(J.FlexAxisInParent);
				const double Flex = FMath::RadiansToDegrees(FMath::Atan2((Dp ^ Dc) | Z, Dp | Dc)) - J.RestBend;
				const double Beyond = J.ExtensionLimit - Flex;
				if (Beyond > WorstHinge)
				{
					WorstHinge = Beyond;
					HingeJoint = Bodies[J.Child].Bone;
				}
			}
		}
	}
	// The end: joints past their limits, two in a row of one chain an accordion; limbs under the trunk; how it lies.
	TMap<int32, TArray<int32>> PastAlong; // chain -> positions along it of the joints past the fold limit
	for (const FJointRead& J : Joints)
	{
		FBodyInstance* C = BodyAt(J.Child);
		FBodyInstance* P = BodyAt(J.Parent);
		if (!C || !P || J.Chain == INDEX_NONE || bNaN) continue;
		const FQuat Relative = (P->GetUnrealWorldTransform().GetRotation() * J.Frame2.GetRotation()).Inverse() * (C->GetUnrealWorldTransform().GetRotation() * J.Frame1.GetRotation());
		if (PastLimits(*J.Instance, Relative) > In.AccordionDeg) PastAlong.FindOrAdd(J.Chain).Add(J.Along);
	}
	TArray<FString> Folded;
	for (TPair<int32, TArray<int32>>& Each : PastAlong)
	{
		Each.Value.Sort();
		for (int32 I = 1; I < Each.Value.Num(); ++I)
		{
			if (Each.Value[I] == Each.Value[I - 1] + 1)
			{
				Folded.Add(In.Anatomy.Chains[Each.Key].Kind + TEXT(" at ") + In.Skeleton.Bones[In.Anatomy.Chains[Each.Key].Bones[Each.Value[I]]].Name.ToString());
				break;
			}
		}
	}
	TArray<FString> Pinned;
	for (int32 L : Trunk.Limbs)
	{
		FBodyInstance* LB = BodyAt(L);
		if (!LB || bNaN) continue;
		const FVector3d LP = LB->GetCOMPosition();
		for (int32 T : Trunk.Trunk)
		{
			FBodyInstance* TB = BodyAt(T);
			if (!TB || Bodies[T].Shapes.IsEmpty()) continue;
			const FVector3d TP = TB->GetCOMPosition();
			const double R = Bodies[T].Shapes[0].Radius;
			if (FVector2d::Distance(FVector2d(LP.X, LP.Y), FVector2d(TP.X, TP.Y)) < 0.75 * R && TP.Z - LP.Z > 0.5 * R)
			{
				Pinned.Add(Bodies[L].Bone.ToString() + TEXT(" under ") + Bodies[T].Bone.ToString());
				break;
			}
		}
	}
	// How it lies; a lie the get-up table meets with a roll first is a trap only if the roll fails.
	const FSimBody Sim{Comp, World};
	FString Lies = TEXT("unknown");
	FRoll Roll;
	FVector3d RollAxis = FVector3d::ZeroVector;
	bool bTrap = !Pinned.IsEmpty();
	if (!bNaN && ReadLie(In, Trunk, Sim, Lies, RollAxis) && !RollAxis.IsNearlyZero()) bTrap |= !RollOut(In, Bodies, Trunk, Sim, RollAxis, Roll);
	const double Ratio = MaxKE / FMath::Max(EnergyIn, 1e-6);
	const bool bExploded = bNaN || Ratio > In.MaxEnergyRatio;
	Tally.bExploded = bExploded;
	Tally.bDetached = MaxApart > In.MaxDetachment;
	Tally.bInverted = WorstHinge > In.HingeTolerance;
	Tally.bFolded = !Folded.IsEmpty();
	Tally.bTrap = bTrap;
	Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("scenario"), S.Name);
	Row->SetStringField(TEXT("what"), S.What);
	Row->SetNumberField(TEXT("steps"), Steps);
	Row->SetNumberField(TEXT("mass"), MassSum);
	Row->SetBoolField(TEXT("nan"), bNaN);
	Row->SetNumberField(TEXT("energyIn"), EnergyIn);
	Row->SetNumberField(TEXT("maxKineticEnergy"), MaxKE);
	Row->SetNumberField(TEXT("energyRatio"), Ratio);
	Row->SetNumberField(TEXT("maxDetachment"), MaxApart);
	if (!ApartJoint.IsNone()) Row->SetStringField(TEXT("detachmentJoint"), ApartJoint.ToString());
	Row->SetNumberField(TEXT("worstHingeExtension"), WorstHinge);
	if (!HingeJoint.IsNone()) Row->SetStringField(TEXT("hingeJoint"), HingeJoint.ToString());
	Row->SetNumberField(TEXT("worstPastLimits"), WorstPast);
	if (!PastJoint.IsNone()) Row->SetStringField(TEXT("pastLimitsJoint"), PastJoint.ToString() + TEXT(" ") + PastAxis);
	if (HitBody != INDEX_NONE)
	{
		Row->SetStringField(TEXT("hitBody"), Bodies[HitBody].Bone.ToString());
		Row->SetObjectField(TEXT("impulse"), McpCharJson::Vec(Impulse));
	}
	TArray<TSharedPtr<FJsonValue>> F, Pn;
	for (const FString& X : Folded) F.Add(MakeShared<FJsonValueString>(X));
	for (const FString& X : Pinned) Pn.Add(MakeShared<FJsonValueString>(X));
	Row->SetArrayField(TEXT("accordion"), F);
	Row->SetArrayField(TEXT("pinned"), Pn);
	Row->SetStringField(TEXT("lies"), Lies);
	if (!Roll.RolledTo.IsEmpty())
	{
		Row->SetStringField(TEXT("rolledTo"), Roll.RolledTo);
		Row->SetNumberField(TEXT("rollSpeed"), Roll.Speed);
		Row->SetNumberField(TEXT("rollTurned"), Roll.Turned);
	}
	if (FBodyInstance* PB = BodyAt(Trunk.Pelvis)) Row->SetObjectField(TEXT("pelvisAt"), McpCharJson::Vec(PB->GetCOMPosition()));
	Scene.RemoveComponent(Comp);
	Scene.RemoveComponent(Floor);
	return true;
}
} // namespace McpRagdoll
