// Copyright (c) 2025 EngineWire Contributors
//
// prove_ragdoll's proof: the rest checks (bodies that collide and overlap deeper than the limit, joints whose reference
// pose lies outside their own limits) and the five scenarios (McpRagdollScenario) under the solver iterations that relax
// a joint error along the body tree's longest chain, as rules.

#include "Ragdoll/McpRagdollProof.h"
#include "McpCharJson.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "PhysicsEngine/PhysicsAsset.h"

namespace McpRagdoll
{
using namespace McpAutoRig;

bool Prove(const FProofInput& In, const TSharedPtr<FJsonObject>& Proof, FString& OutError)
{
	const UPhysicsAsset& Asset = *In.Asset;
	const TArray<FAssetBody> Bodies = ReadBodies(Asset, In.Skeleton);
	const int32 NB = Bodies.Num();
	if (NB == 0)
	{
		OutError = FString::Printf(TEXT("%s has no bodies"), *Asset.GetName());
		return false;
	}
	TArray<TSharedPtr<FJsonValue>> Notes;
	// Which pairs a joint ties (the joint keeps them from colliding when it disables collision).
	TSet<TPair<int32, int32>> Joined;
	const TArray<FJointRead> Joints = ReadJoints(In, Bodies, Joined);
	// Rest: bodies that collide and overlap deeper than the limit.
	int32 PairsChecked = 0, Unchecked = 0;
	TArray<TSharedPtr<FJsonValue>> Overlaps;
	for (int32 A = 0; A < NB; ++A)
	{
		Unchecked += Bodies[A].Unchecked;
		for (int32 B = A + 1; B < NB; ++B)
		{
			if (!Asset.IsCollisionEnabled(A, B) || Joined.Contains({A, B})) continue;
			if (Bodies[A].Shapes.IsEmpty() || Bodies[B].Shapes.IsEmpty()) continue;
			++PairsChecked;
			const double Gap = BodyGap(Bodies[A], Bodies[B]);
			if (Gap < -In.MaxPenetration)
			{
				TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
				Row->SetStringField(TEXT("a"), Bodies[A].Bone.ToString());
				Row->SetStringField(TEXT("b"), Bodies[B].Bone.ToString());
				Row->SetNumberField(TEXT("depth"), -Gap);
				Overlaps.Add(MakeShared<FJsonValueObject>(Row));
			}
		}
	}
	// Rest: joints whose reference pose lies outside their own limits (the first step would snap them).
	TArray<TSharedPtr<FJsonValue>> OutsideAtRest;
	for (const FJointRead& J : Joints)
	{
		const int32 Bone = Bodies[J.Child].BoneIndex, ParentBone = Bodies[J.Parent].BoneIndex;
		if (Bone == INDEX_NONE || ParentBone == INDEX_NONE) continue;
		const FQuat Relative = (In.Skeleton.Bones[ParentBone].Component.GetRotation() * J.Frame2.GetRotation()).Inverse()
			* (In.Skeleton.Bones[Bone].Component.GetRotation() * J.Frame1.GetRotation());
		const double Past = PastLimits(*J.Instance, Relative);
		if (Past > 1.0)
		{
			const FVector3d A = SwingTwist(Relative);
			TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("joint"), Bodies[J.Child].Bone.ToString());
			Row->SetNumberField(TEXT("pastDeg"), Past);
			Row->SetNumberField(TEXT("twist"), A.X);
			Row->SetNumberField(TEXT("swing1"), A.Y);
			Row->SetNumberField(TEXT("swing2"), A.Z);
			OutsideAtRest.Add(MakeShared<FJsonValueObject>(Row));
		}
	}
	if (Unchecked) Notes.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%d box or convex shapes are not measured at rest"), Unchecked)));
	const FTrunk Trunk = ReadTrunk(In, Bodies);
	// Solver iterations: Gauss-Seidel relaxes a joint error along the body tree's longest chain at the rate of the path
	// graph's slowest mode, so the count is what takes that mode to a quarter (PositionIterationsFor). A skeletal mesh
	// component gives every body its own counts (SkeletalMeshComponentPhysics), so they are set on the component, as a
	// game sets them on the ragdoll's.
	TArray<TPair<int32, int32>> Edges;
	for (const FJointRead& J : Joints) Edges.Add({J.Child, J.Parent});
	const int32 Diameter = TreeDiameter(NB, Edges);
	const int32 Iterations = In.PositionIterations > 0 ? In.PositionIterations : PositionIterationsFor(Diameter);
	const FScenario Scenarios[5] = {
		{TEXT("collapse"), TEXT("stands at rest on the floor and falls"), 1.0, false, FVector3d::ZeroVector, TEXT("")},
		{TEXT("hit_front"), TEXT("hit from the front on the upper body"), 1.0, false, In.Anatomy.Forward, TEXT("thorax head neck")},
		{TEXT("hit_side"), TEXT("hit from its left on the middle"), 1.0, false, In.Anatomy.Lateral, TEXT("abdomen pelvis")},
		{TEXT("high_fall"), TEXT("falls three metres"), 300.0, false, FVector3d::ZeroVector, TEXT("")},
		{TEXT("on_front"), TEXT("drops onto its front from 20 cm"), 20.0, true, FVector3d::ZeroVector, TEXT("")},
	};
	int32 Explosions = 0, Detached = 0, Inverted = 0, Accordions = 0, Traps = 0;
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const FScenario& S : Scenarios)
	{
		TSharedPtr<FJsonObject> Row;
		FScenarioTally Tally;
		if (!RunScenario(In, Bodies, Joints, Trunk, Iterations, S, Row, Tally, OutError)) return false;
		Explosions += Tally.bExploded;
		Detached += Tally.bDetached;
		Inverted += Tally.bInverted;
		Accordions += Tally.bFolded;
		Traps += Tally.bTrap;
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	const int32 N = UE_ARRAY_COUNT(Scenarios);
	TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
	Rules->SetObjectField(TEXT("interpenetration"), McpCharJson::Rule(PairsChecked, Overlaps.Num(),
		FString::Printf(TEXT("%d of %d colliding pairs overlap at rest deeper than %.2f cm"), Overlaps.Num(), PairsChecked, In.MaxPenetration)));
	Rules->SetObjectField(TEXT("rest_limits"), McpCharJson::Rule(Joints.Num(), OutsideAtRest.Num(),
		FString::Printf(TEXT("%d of %d joints lie more than a degree outside their limits in the reference pose"), OutsideAtRest.Num(), Joints.Num())));
	Rules->SetObjectField(TEXT("explosion"), McpCharJson::Rule(N, Explosions, FString::Printf(TEXT("%d of %d scenarios went NaN or past %.1f times the energy put in"), Explosions, N, In.MaxEnergyRatio)));
	Rules->SetObjectField(TEXT("detachment"), McpCharJson::Rule(N, Detached, FString::Printf(TEXT("%d of %d scenarios pulled a joint apart more than %.1f cm"), Detached, N, In.MaxDetachment)));
	Rules->SetObjectField(TEXT("inverted_hinges"), McpCharJson::Rule(N, Inverted, FString::Printf(TEXT("%d of %d scenarios bent a hinge more than %.0f degrees past its extension"), Inverted, N, In.HingeTolerance)));
	Rules->SetObjectField(TEXT("accordion"), McpCharJson::Rule(N, Accordions, FString::Printf(TEXT("%d of %d scenarios ended with two joints in a row folded %.0f degrees past their limits"), Accordions, N, In.AccordionDeg)));
	Rules->SetObjectField(TEXT("getup"), McpCharJson::Rule(N, Traps, FString::Printf(TEXT("%d of %d scenarios ended in a get-up trap (a limb pinned under the trunk, or a lie the get-up table rolls out of that the roll could not leave)"), Traps, N)));
	Proof->SetObjectField(TEXT("rules"), Rules);
	Proof->SetArrayField(TEXT("scenarios"), Rows);
	Proof->SetArrayField(TEXT("overlaps"), Overlaps);
	Proof->SetArrayField(TEXT("outsideAtRest"), OutsideAtRest);
	Proof->SetArrayField(TEXT("notes"), Notes);
	Proof->SetNumberField(TEXT("stepHz"), 1.0 / In.Dt);
#if MCP_HAS_BODY_ITERATION_OVERRIDE
	Proof->SetNumberField(TEXT("positionIterations"), Iterations);
#else
	Notes.Add(MakeShared<FJsonValueString>(TEXT("this engine has no per-body solver iterations: the project's are used")));
	Proof->SetArrayField(TEXT("notes"), Notes);
#endif
	Proof->SetNumberField(TEXT("treeDiameter"), Diameter);
	const int32 Failed = (Overlaps.Num() > 0) + (OutsideAtRest.Num() > 0) + (Explosions > 0) + (Detached > 0) + (Inverted > 0) + (Accordions > 0) + (Traps > 0);
	Proof->SetStringField(TEXT("verdict"), Failed ? TEXT("fail") : TEXT("pass"));
	Proof->SetNumberField(TEXT("failedRules"), Failed);
	return true;
}
} // namespace McpRagdoll
