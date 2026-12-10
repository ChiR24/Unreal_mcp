// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics verify_stylized_rom: the whole stylized rig through its range of motion, skinned on the CPU and
// tested for faces pushed through each other (McpSpatial::CrossingTriangles, a BVH sweep with exact triangle tests):
// every weighted bone to the ends of its range (the auto-rig sweep), every morph target at full weight, every lattice
// at random control point moves both ways, and random poses that combine bent bones, morphs and lattices.

#include "Stylized/McpStylizedSkin.h"
#include "McpCharJson.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EngineWireSubsystem.h"
#include "Math/RandomStream.h"

namespace McpStylized
{
namespace
{
struct FShape
{
	FString Name;
	TMap<int32, double> Weights;  // morph -> weight
	TMap<int32, FQuat> Bends;     // bone -> local turn
};

struct FRig
{
	const McpAutoRig::FTarget* T = nullptr;
	TArray<TArray<McpAutoRig::FInfluence>> W;
	TArray<FName> Morphs;
	TArray<const TArray<FVector3f>*> Deltas;
	TArray<int32> Dominant;       // per triangle
	TArray<bool> InLattice;       // per vertex: a lattice morph moves it
	TSet<uint64> Rest;
	TSet<int32> Overlap;          // triangles crossing another at rest: left out
	double Weld = 0.0;
};

uint64 Key(int32 A, int32 B) { return (uint64(FMath::Min(A, B)) << 32) | uint64(FMath::Max(A, B)); }

// New crossings of a pose: within one part (both triangles held most by one bone, or one in a moved lattice region:
// the surface pushed through itself) and between parts (skin meeting skin).
void Cross(const FRig& R, const FShape& S, int32& Self, int32& Contact)
{
	const McpAutoRig::FTarget& T = *R.T;
	TArray<FVector3d> Rest = T.Surface.Positions;
	for (const TPair<int32, double>& M : S.Weights)
	{
		for (int32 V = 0; V < Rest.Num(); ++V) Rest[V] += M.Value * FVector3d((*R.Deltas[M.Key])[V]);
	}
	TArray<int32> Parents;
	TArray<FTransform> Local;
	for (const McpAutoRig::FBone& B : T.Skeleton.Bones) { Parents.Add(B.Parent); Local.Add(B.Local); }
	for (const TPair<int32, FQuat>& Bend : S.Bends) Local[Bend.Key].SetRotation(Local[Bend.Key].GetRotation() * Bend.Value);
	TArray<FTransform> Comp;
	ComposePose(Parents, Local, Comp);
	McpSpatial::FMesh Mesh;
	Mesh.Positions = SkinSurface(T, R.W, Comp, &Rest);
	Mesh.Indices = T.Surface.Triangles;
	Self = Contact = 0;
	for (const TPair<int32, int32>& X : McpSpatial::CrossingTriangles(Mesh, R.Weld))
	{
		if (R.Rest.Contains(Key(X.Key, X.Value)) || R.Overlap.Contains(X.Key) || R.Overlap.Contains(X.Value)) continue;
		bool bLattice = false;
		for (int32 K = 0; K < 3; ++K) bLattice |= R.InLattice[T.Surface.Triangles[3 * X.Key + K]] || R.InLattice[T.Surface.Triangles[3 * X.Value + K]];
		(bLattice || R.Dominant[X.Key] == R.Dominant[X.Value] ? Self : Contact) += 1;
	}
}
} // namespace

bool HandleVerifyStylizedRom(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	McpAutoRig::FTarget T;
	FString Why, Code;
	McpSkinSource::FSourceMesh Source;
	if (!McpAutoRig::LoadTarget(Payload, false, T, Why, Code) || !McpSkinSource::Read(T.Mesh, 0, true, Source, Code, Why))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	FRig R;
	R.T = &T;
	R.W = McpAutoRig::WeightsOf(T);
	R.InLattice.Init(false, T.Surface.Positions.Num());
	TMap<FString, TArray<int32>> Lattices;  // lattice name -> its morphs
	TArray<int32> Plain;
	for (const TPair<FName, TArray<FVector3f>>& M : Source.Morphs)
	{
		if (M.Value.Num() != T.Surface.Positions.Num()) continue;
		const int32 I = R.Morphs.Add(M.Key);
		R.Deltas.Add(&M.Value);
		FString Name = M.Key.ToString(), Lattice;
		if (Name.StartsWith(TEXT("FFD_")) && Name.Mid(4).Split(TEXT("_"), &Lattice, nullptr))
		{
			Lattices.FindOrAdd(Lattice).Add(I);
			for (int32 V = 0; V < M.Value.Num(); ++V) R.InLattice[V] |= !M.Value[V].IsNearlyZero();
		}
		else Plain.Add(I);
	}
	const int32 NT = T.Surface.Triangles.Num() / 3;
	R.Dominant.SetNum(NT);
	for (int32 Tr = 0; Tr < NT; ++Tr)
	{
		TMap<int32, float> Sum;
		for (int32 K = 0; K < 3; ++K) for (const McpAutoRig::FInfluence& I : R.W[T.Surface.Triangles[3 * Tr + K]]) Sum.FindOrAdd(I.Bone) += I.Weight;
		float Best = -1.f;
		for (const TPair<int32, float>& S : Sum) if (S.Value > Best) { Best = S.Value; R.Dominant[Tr] = S.Key; }
	}
	{
		McpSpatial::FMesh Rest;
		Rest.Positions = T.Surface.Positions;
		Rest.Indices = T.Surface.Triangles;
		FBox3d Bounds(T.Surface.Positions);
		R.Weld = 1e-6 * FMath::Max(Bounds.GetSize().Size(), 1e-3);
		for (const TPair<int32, int32>& X : McpSpatial::CrossingTriangles(Rest, R.Weld))
		{
			R.Rest.Add(Key(X.Key, X.Value));
			R.Overlap.Add(X.Key);
			R.Overlap.Add(X.Value);
		}
	}
	// The shape poses: each plain morph at full weight, each lattice at random moves both ways, then combinations.
	const double Reach = McpCharJson::Number(Payload, TEXT("latticeReach"), 1.0, 0.0, 4.0);
	const int32 LatticePoses = static_cast<int32>(McpCharJson::Number(Payload, TEXT("latticePoses"), 6.0, 0.0, 50.0));
	const int32 Combined = static_cast<int32>(McpCharJson::Number(Payload, TEXT("combinedPoses"), 8.0, 0.0, 100.0));
	const int32 MaxNew = static_cast<int32>(McpCharJson::Number(Payload, TEXT("maxNewIntersections"), 0.0, 0.0, 1e9));
	const double BendDeg = McpCharJson::Number(Payload, TEXT("bendDeg"), 45.0, 0.0, 170.0);
	FRandomStream Random(static_cast<int32>(McpCharJson::Number(Payload, TEXT("seed"), 28.0, 0.0, 1e9)));
	TArray<FShape> Shapes, Mixed;
	for (int32 I : Plain) { FShape S; S.Name = R.Morphs[I].ToString(); S.Weights.Add(I, 1.0); Shapes.Add(S); }
	for (const TPair<FString, TArray<int32>>& L : Lattices)
	{
		for (int32 P = 0; P < LatticePoses; ++P)
		{
			FShape S;
			S.Name = FString::Printf(TEXT("%s #%d"), *L.Key, P + 1);
			for (int32 I : L.Value) S.Weights.Add(I, Random.FRandRange(-Reach, Reach));
			Shapes.Add(S);
		}
	}
	TArray<int32> Swept;
	for (int32 B = 0; B < T.Skeleton.Bones.Num(); ++B) if (T.Skeleton.Bones[B].Parent != INDEX_NONE) Swept.Add(B);
	for (int32 P = 0; P < Combined && Swept.Num(); ++P)
	{
		FShape S;
		S.Name = FString::Printf(TEXT("combined #%d"), P + 1);
		for (int32 K = 0; K < 3; ++K) S.Bends.Add(Swept[Random.RandHelper(Swept.Num())], FQuat(Random.GetUnitVector(), FMath::DegreesToRadians(Random.FRandRange(-BendDeg, BendDeg))));
		for (int32 I : Plain) if (Random.FRand() < 0.5f) S.Weights.Add(I, Random.FRand());
		for (const TPair<FString, TArray<int32>>& L : Lattices) for (int32 I : L.Value) S.Weights.Add(I, Random.FRandRange(-Reach, Reach));
		Mixed.Add(S);
	}
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	auto Run = [&](const TArray<FShape>& List, const TCHAR* Field, int32& Failed)
	{
		TArray<TSharedPtr<FJsonValue>> Rows;
		Failed = 0;
		for (const FShape& S : List)
		{
			int32 SelfX = 0, Contact = 0;
			Cross(R, S, SelfX, Contact);
			Failed += SelfX > MaxNew;
			TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("pose"), S.Name);
			Row->SetNumberField(TEXT("newCrossings"), SelfX);
			Row->SetNumberField(TEXT("contactCrossings"), Contact);
			Rows.Add(MakeShared<FJsonValueObject>(Row));
		}
		Result->SetArrayField(Field, Rows);
	};
	int32 ShapeFailed = 0, MixedFailed = 0;
	Run(Shapes, TEXT("shapes"), ShapeFailed);
	Run(Mixed, TEXT("combined"), MixedFailed);
	// The bones alone, through their ranges, by the auto-rig sweep.
	McpAutoRig::FSweepOptions Sweep = McpAutoRig::ReadSweep(Payload);
	Sweep.MaxNewIntersections = MaxNew;
	Sweep.bSkipRestOverlap = true;
	const TSharedPtr<FJsonObject> Bones = McpAutoRig::SweepDeformation(T.Surface, T.Skeleton, R.W, Sweep);
	Result->SetObjectField(TEXT("bones"), Bones);
	Result->SetStringField(TEXT("skeletalMeshPath"), T.Mesh->GetPathName());
	Result->SetNumberField(TEXT("morphs"), Plain.Num());
	Result->SetNumberField(TEXT("lattices"), Lattices.Num());
	Result->SetNumberField(TEXT("restCrossings"), R.Rest.Num());
	Result->SetNumberField(TEXT("restOverlapTriangles"), R.Overlap.Num());
	TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
	const TSharedPtr<FJsonObject> BoneRule = Bones->GetObjectField(TEXT("rules"))->GetObjectField(TEXT("rom_self_intersection"));
	Rules->SetObjectField(TEXT("rom_bones"), BoneRule);
	Rules->SetObjectField(TEXT("rom_shapes"), McpCharJson::Rule(Shapes.Num(), ShapeFailed, FString::Printf(TEXT("%d of %d morph and lattice poses push the surface through itself (more than %d new crossings within one part)"), ShapeFailed, Shapes.Num(), MaxNew)));
	Rules->SetObjectField(TEXT("rom_combined"), McpCharJson::Rule(Mixed.Num(), MixedFailed, FString::Printf(TEXT("%d of %d poses combining bent bones (up to %.0f degrees), morphs and lattices push the surface through itself"), MixedFailed, Mixed.Num(), BendDeg)));
	Result->SetObjectField(TEXT("rules"), Rules);
	const bool bPass = !ShapeFailed && !MixedFailed && BoneRule->GetNumberField(TEXT("failed")) == 0;
	Result->SetStringField(TEXT("verdict"), bPass ? TEXT("pass") : TEXT("fail"));
	Self.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Range of motion of %s: %d shape and %d combined poses; %s"), *T.Mesh->GetName(), Shapes.Num(), Mixed.Num(), bPass ? TEXT("pass") : TEXT("fail")), Result);
	return true;
}
} // namespace McpStylized
