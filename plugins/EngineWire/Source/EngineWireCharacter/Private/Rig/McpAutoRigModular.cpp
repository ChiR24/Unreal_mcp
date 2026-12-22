// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics assemble_modular_rig: a Modular Control Rig built for a skeletal mesh
// from its own skeleton. The bone tree is classified by shape (ClassifyChains: spine, neck, shoulders, arms, legs,
// fingers, tails, other chains), each chain gets the engine's module for it (ControlRigModules: Spine, Neck, Shoulder,
// Arm, Leg, Finger, Tail, Chain) under a Root module, its primary connector is wired to the chain's first bone and its
// secondary connectors resolved by the module's own rules (then by role: an end connector to the chain's end). The rig
// is compiled and proved headless: every required connector resolved, the controls built, the rest pose kept exactly
// when nothing is touched, and each module's controls moving its own bones. The pack reads the mesh and finds the chains
// here; the rig is built by the EngineWireModularRig module (McpModularAssemble), the only one linking Control Rig.

#include "Rig/McpAutoRigActions.h"
#include "Rig/McpAutoRig.h"

#include "Domains/Skeleton/SkinWeights/McpSkeletonSkinWeightSource.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/SkeletalMesh.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "McpRigSolvers.h"
#include "Misc/PackageName.h"

namespace McpAutoRig
{
bool HandleAssembleModularRig(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	// The rig itself is built by EngineWireModularRig, loaded only where Control Rig loads and registering its solver only
	// where the engine has the modular rig controller's API.
	McpRig::IModularRigSolver* Solver = McpRig::FindSolver<McpRig::IModularRigSolver>();
	if (!Solver)
	{
		Self.SendAutomationError(Socket, RequestId, TEXT("assemble_modular_rig needs Modular Control Rig (UE 5.6 and later with the Control Rig plugin)"), TEXT("NOT_SUPPORTED"));
		return true;
	}
	FString MeshPath, OutPath;
	Payload->TryGetStringField(TEXT("skeletalMeshPath"), MeshPath);
	Payload->TryGetStringField(TEXT("outputPath"), OutPath);
	USkeletalMesh* Mesh = MeshPath.IsEmpty() ? nullptr : Cast<USkeletalMesh>(McpLoadAsset(SanitizeProjectRelativePath(MeshPath)));
	if (!Mesh)
	{
		Self.SendAutomationError(Socket, RequestId, MeshPath.IsEmpty() ? TEXT("skeletalMeshPath is required") : *FString::Printf(TEXT("No skeletal mesh at %s"), *MeshPath),
			MeshPath.IsEmpty() ? TEXT("MISSING_PARAMETER") : TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	if (OutPath.IsEmpty()) OutPath = FString::Printf(TEXT("/Game/ControlRigs/CR_%s"), *Mesh->GetName());
	if (OutPath.Contains(TEXT("."))) OutPath = OutPath.Left(OutPath.Find(TEXT(".")));
	if (!OutPath.StartsWith(TEXT("/Game/")) || !FPackageName::IsValidLongPackageName(OutPath))
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("outputPath %s is not a valid /Game asset path"), *OutPath), TEXT("INVALID_PATH"));
		return true;
	}
	// Engine content, a path outside a restricted caller's prefixes, and an asset already there are refused before
	// anything is made (a rig is assembled once, then edited).
	FString PathError, PathCode;
	if (!McpCheckNewAssetPath(OutPath, PathError, PathCode))
	{
		Self.SendAutomationError(Socket, RequestId, PathError, PathCode);
		return true;
	}
	// The skeleton and the solid, to know the deform bones (joints inside the body) from helpers outside it.
	FSkeleton Skeleton;
	const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
	for (int32 I = 0; I < Ref.GetRawBoneNum(); ++I)
	{
		FBone B;
		B.Name = Ref.GetRawRefBoneInfo()[I].Name;
		B.Parent = Ref.GetRawParentIndex(I);
		B.Local = Ref.GetRawRefBonePose()[I];
		Skeleton.Bones.Add(B);
	}
	Skeleton.Resolve();
	FAnatomy Anatomy;
	bool bAnatomy = false;
	TArray<FChain> Chains;
	{
		McpSkinSource::FSourceMesh Source;
		FString Code, Why;
		if (McpSkinSource::Read(Mesh, 0, false, Source, Code, Why))
		{
			FSurface Surface;
			for (const FVector3f& P : Source.Positions) Surface.Positions.Add(FVector3d(P));
			Surface.Triangles = Source.Triangles;
			FString AnatomyWhy;
			bAnatomy = ClassifyAnatomy(Surface, Skeleton, Anatomy, AnatomyWhy);
			Chains = Anatomy.Chains;
		}
	}
	// Without a readable surface (or a spine inside it) every bone counts as a deform bone.
	if (!bAnatomy) Chains = ClassifyChains(Skeleton, TArray<bool>(), FMirror());
	// A four-legged body takes the animal modules: the spine and neck as an animal's, each leg as a digitigrade
	// leg from its first bone (a foreleg from the shoulder blade).
	const bool bQuadruped = bAnatomy && Anatomy.bQuadruped;
	if (bQuadruped)
	{
		TArray<FChain> Animal;
		TArray<int32> NewIndex;
		NewIndex.Init(INDEX_NONE, Chains.Num());
		for (int32 K = 0; K < Chains.Num(); ++K)
		{
			FChain C = Chains[K];
			C.Parent = C.Parent != INDEX_NONE ? NewIndex[C.Parent] : INDEX_NONE;
			if (C.Kind == TEXT("spine")) C.Kind = TEXT("animalspine");
			else if (C.Kind == TEXT("neck")) C.Kind = TEXT("animalneck");
			// Every leg, fore or hind, is the digitigrade three-segment limb: a foreleg's scapula, humerus and radius
			// zig-zag as a hind leg's femur, tibia and metatarsus do, the metacarpus and toes as the paw.
			else if (C.Kind == TEXT("leg")) C.Kind = TEXT("hindleg");
			NewIndex[K] = Animal.Add(C);
		}
		Chains = MoveTemp(Animal);
	}
	if (Chains.Num() == 0)
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s has no chain of bones to rig"), *Mesh->GetPathName()), TEXT("NO_CHAINS"));
		return true;
	}
	McpRig::FModularRigRequest Request;
	Request.Mesh = Mesh;
	Request.OutPath = OutPath;
	Request.Skeleton = MoveTemp(Skeleton);
	Request.Chains = MoveTemp(Chains);
	Request.bAnatomy = bAnatomy;
	if (bAnatomy)
	{
		Request.Lateral = Anatomy.Lateral;
		Request.Forward = Anatomy.Forward;
		Request.Up = Anatomy.Up;
	}
	Request.Payload = Payload;
	McpRig::FModularRigResult Assembled;
	if (!Solver->Assemble(Request, Assembled))
	{
		// A rig assembled and then discarded sends its module rows and proof with the error.
		if (Assembled.Result.IsValid()) Self.SendAutomationResponse(Socket, RequestId, false, Assembled.Error, Assembled.Result, Assembled.Code);
		else Self.SendAutomationError(Socket, RequestId, Assembled.Error, Assembled.Code);
		return true;
	}
	Self.SendAutomationResponse(Socket, RequestId, true, Assembled.Message, Assembled.Result);
	return true;
}
} // namespace McpAutoRig