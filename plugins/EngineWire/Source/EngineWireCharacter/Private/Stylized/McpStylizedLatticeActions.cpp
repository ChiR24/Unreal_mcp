// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics compile_stylized_rig: free-form deformation lattices written as basis morph targets into a
// skeletal mesh's source data, then proved on the morph targets its rebuild made: random lattice poses blended from
// the built morphs against the Bernstein sum evaluated directly.

#include "Stylized/McpStylized.h"
#include "Rig/McpAutoRigActions.h"
#include "McpCharJson.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/SkeletalMesh.h"
#if __has_include("Engine/SkinnedAssetCommon.h") // FSkeletalMeshLODInfo on 5.1+; SkeletalMesh.h includes it only from 5.5
#include "Engine/SkinnedAssetCommon.h"
#endif
#include "EngineWireSubsystem.h"
#include "HAL/PlatformTime.h"

namespace McpStylized
{
namespace
{
struct FAsked
{
	FLattice Lattice;
	TArray<int32> Vertices;  // the vertices the box was fitted around
};

// The lattices of the payload, boxed around the vertices their bones (and the bones' subtrees) hold most.
bool ReadLattices(const TSharedPtr<FJsonObject>& Payload, const McpAutoRig::FTarget& T, TArray<FAsked>& Out, FString& Why, FString& Code)
{
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!Payload->TryGetArrayField(TEXT("lattices"), Items) || Items->Num() == 0)
	{
		Why = TEXT("lattices: give at least one {name, bones?, points?, continuity?, padding?}");
		Code = TEXT("MISSING_PARAMETER");
		return false;
	}
	const TArray<TArray<McpAutoRig::FInfluence>> Weights = McpAutoRig::WeightsOf(T);
	for (const TSharedPtr<FJsonValue>& V : *Items)
	{
		const TSharedPtr<FJsonObject> O = V->AsObject();
		FAsked A;
		A.Lattice.Name = McpCharJson::String(O, TEXT("name"), TEXT(""));
		bool bName = !A.Lattice.Name.IsEmpty() && A.Lattice.Name.Len() <= 32;
		for (const TCHAR Ch : A.Lattice.Name) bName &= FChar::IsAlnum(Ch);
		if (!bName)
		{
			Why = FString::Printf(TEXT("lattices: '%s' is not a usable name (up to 32 letters and digits)"), *A.Lattice.Name);
			Code = TEXT("INVALID_ARGUMENT");
			return false;
		}
		TArray<bool> Held;
		Held.Init(false, T.Skeleton.Bones.Num());
		const TArray<TSharedPtr<FJsonValue>>* Bones = nullptr;
		const bool bWhole = !O->TryGetArrayField(TEXT("bones"), Bones) || Bones->Num() == 0;
		if (!bWhole)
		{
			for (const TSharedPtr<FJsonValue>& B : *Bones)
			{
				const int32 Index = T.Skeleton.Find(FName(*B->AsString()));
				if (Index == INDEX_NONE)
				{
					Why = FString::Printf(TEXT("lattices.%s: %s has no bone %s"), *A.Lattice.Name, *T.Mesh->GetPathName(), *B->AsString());
					Code = TEXT("BONE_NOT_FOUND");
					return false;
				}
				Held[Index] = true;
			}
			if (McpCharJson::Flag(O, TEXT("withChildren"), true))
			{
				for (int32 I = 0; I < Held.Num(); ++I)
				{
					const int32 P = T.Skeleton.Bones[I].Parent;
					if (P >= 0 && Held[P]) Held[I] = true;
				}
			}
		}
		TArray<FVector3d> Points;
		for (int32 Vx = 0; Vx < Weights.Num(); ++Vx)
		{
			float W = 0.f;
			for (const McpAutoRig::FInfluence& I : Weights[Vx]) W += Held[I.Bone] ? I.Weight : 0.f;
			if (bWhole || W >= 0.5f)
			{
				A.Vertices.Add(Vx);
				Points.Add(T.Surface.Positions[Vx]);
			}
		}
		if (Points.Num() < 4)
		{
			Why = FString::Printf(TEXT("lattices.%s: its bones hold %d vertices of %s; a lattice needs a part of the mesh to cage"), *A.Lattice.Name, Points.Num(), *T.Mesh->GetName());
			Code = TEXT("EMPTY_REGION");
			return false;
		}
		const FString Name = A.Lattice.Name;
		A.Lattice = FitBox(Points, McpCharJson::Number(O, TEXT("padding"), 0.05, 0.0, 1.0));
		A.Lattice.Name = Name;
		const int32 Count = static_cast<int32>(McpCharJson::Number(O, TEXT("points"), 4.0, 2.0, 8.0));
		for (int32 Ax = 0; Ax < 3; ++Ax) A.Lattice.Points[Ax] = Count;
		// A box that holds only part of the mesh keeps its outer layer still (C0 where the surface leaves it), or two
		// (C1); one around the whole mesh moves every control point.
		const int32 Continuity = static_cast<int32>(McpCharJson::Number(O, TEXT("continuity"), 0.0, 0.0, 1.0));
		A.Lattice.Frozen = bWhole ? 0 : Continuity + 1;
		if (A.Lattice.Movable().Num() == 0)
		{
			Why = FString::Printf(TEXT("lattices.%s: %d points along each edge with %d still layers on each face leave no control point to move; give points of at least %d"),
				*A.Lattice.Name, Count, A.Lattice.Frozen, 2 * A.Lattice.Frozen + 1);
			Code = TEXT("INVALID_ARGUMENT");
			return false;
		}
		Out.Add(MoveTemp(A));
	}
	return true;
}

} // namespace

bool HandleCompileStylizedRig(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const double Start = FPlatformTime::Seconds();
	McpAutoRig::FTarget T;
	FString Why, Code;
	TArray<FAsked> Asked;
	if (!McpAutoRig::LoadTarget(Payload, true, T, Why, Code) || !ReadLattices(Payload, T, Asked, Why, Code))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	McpSkinSource::FSourceMesh Source;
	if (!McpSkinSource::Read(T.Mesh, 0, true, Source, Code, Why))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	TArray<FName> Names;
	for (const FAsked& A : Asked)
	{
		const FString Prefix = FString::Printf(TEXT("FFD_%s_"), *A.Lattice.Name);
		TSet<FName> Mine;
		for (const FIntVector& C : A.Lattice.Movable())
		{
			for (int32 Ax = 0; Ax < 3; ++Ax)
			{
				const FName N = MorphName(A.Lattice, C, Ax);
				Mine.Add(N);
				Names.Add(N);
				Source.Morphs.Add(N, BasisMorph(A.Lattice, T.Surface.Positions, C, Ax));
			}
		}
		// A lattice compiled again with another grid would leave the old grid's morphs behind.
		for (const TPair<FName, TArray<FVector3f>>& M : Source.Morphs)
		{
			if (M.Key.ToString().StartsWith(Prefix) && !Mine.Contains(M.Key))
			{
				Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("lattices.%s: %s already has %s from a lattice of another grid; delete its FFD_%s_ morph targets (delete_morph_target) or name this lattice otherwise. Nothing was changed."),
					*A.Lattice.Name, *T.Mesh->GetName(), *M.Key.ToString(), *A.Lattice.Name), TEXT("LATTICE_EXISTS"));
				return true;
			}
		}
	}
	// The build drops every morph delta under the mesh's morph threshold (0.015 cm by default), a lattice's far
	// control points' small pulls among them; a smaller one keeps them.
	if (Payload->HasField(TEXT("morphThreshold")))
	{
		if (FSkeletalMeshLODInfo* Info = T.Mesh->GetLODInfo(0))
		{
			T.Mesh->Modify();
			Info->BuildSettings.MorphThresholdPosition = static_cast<float>(McpCharJson::Number(Payload, TEXT("morphThreshold"), 0.015, 1e-5, 1.0));
		}
	}
	TArray<TSharedPtr<FJsonValue>> Dropped;
	if (!McpSkinSource::CheckRenderOnlyMorphs(T.Mesh, Source, McpCharJson::Flag(Payload, TEXT("dropRenderOnlyMorphs"), false), Dropped, Why))
	{
		Self.SendAutomationError(Socket, RequestId, Why, TEXT("RENDER_ONLY_MORPHS"));
		return true;
	}
	if (!McpSkinSource::Write(T.Mesh, 0, Source, false, Names, Why))
	{
		Self.SendAutomationError(Socket, RequestId, Why, TEXT("WRITE_FAILED"));
		return true;
	}
	const int32 Poses = static_cast<int32>(McpCharJson::Number(Payload, TEXT("proofPoses"), 3.0, 1.0, 20.0));
	const double Reach = McpCharJson::Number(Payload, TEXT("proofReach"), 0.5, 0.01, 4.0);
	const double Tolerance = McpCharJson::Number(Payload, TEXT("tolerance"), 0.05, 1e-5, 10.0);
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("skeletalMeshPath"), T.Mesh->GetPathName());
	TArray<TSharedPtr<FJsonValue>> Rows;
	int32 Failed = 0, Morphs = 0;
	for (const FAsked& A : Asked)
	{
		const FLattice& L = A.Lattice;
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("name"), L.Name);
		Row->SetObjectField(TEXT("origin"), McpCharJson::Vec(L.Origin));
		TArray<TSharedPtr<FJsonValue>> Edges;
		for (int32 Ax = 0; Ax < 3; ++Ax) Edges.Add(MakeShared<FJsonValueObject>(McpCharJson::Vec(L.Edge[Ax])));
		Row->SetArrayField(TEXT("edges"), Edges);
		Row->SetNumberField(TEXT("points"), L.Points[0]);
		Row->SetNumberField(TEXT("frozenLayers"), L.Frozen);
		Row->SetNumberField(TEXT("controlPoints"), L.Movable().Num());
		Row->SetNumberField(TEXT("morphs"), 3 * L.Movable().Num());
		Row->SetNumberField(TEXT("regionVertices"), A.Vertices.Num());
		Row->SetStringField(TEXT("morphPattern"), FString::Printf(TEXT("FFD_%s_<i>_<j>_<k>_<X|Y|Z>"), *L.Name));
		Morphs += 3 * L.Movable().Num();
		const TSharedPtr<FJsonObject> Proof = ProveLattice(T.Mesh, L, Poses, Reach);
		const bool bPass = Proof->GetNumberField(TEXT("missingMorphs")) == 0 && Proof->GetNumberField(TEXT("maxError")) <= Tolerance && Proof->GetNumberField(TEXT("outsideMove")) <= Tolerance
			&& Proof->GetNumberField(TEXT("pipelineError")) <= 1e-3;
		Failed += !bPass;
		Row->SetObjectField(TEXT("proof"), Proof);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Result->SetArrayField(TEXT("lattices"), Rows);
	Result->SetNumberField(TEXT("morphs"), Morphs);
	TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
	Rules->SetObjectField(TEXT("ffd_exact"), McpCharJson::Rule(Asked.Num(), Failed, FString::Printf(TEXT("%d of %d lattices' built morph targets, blended at %d random poses of up to %.2f spacings a control point, leave the Bernstein sum by more than %g cm, or the deltas they were built from (less those under the build's morph threshold) by more than 0.001 cm, or move a vertex outside the box"),
		Failed, Asked.Num(), Poses, Reach, Tolerance)));
	Result->SetObjectField(TEXT("rules"), Rules);
	Result->SetStringField(TEXT("verdict"), Failed ? TEXT("fail") : TEXT("pass"));
	McpAutoRig::SaveMesh(T.Mesh, Payload, Result);
	Result->SetNumberField(TEXT("seconds"), FPlatformTime::Seconds() - Start);
	Self.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d lattice morph targets on %s: %s"), Morphs, *T.Mesh->GetName(), Failed ? TEXT("fail") : TEXT("pass")), Result);
	return true;
}
} // namespace McpStylized
