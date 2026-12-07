// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics assemble_modular_rig: a Modular Control Rig built for a skeletal mesh
// from its own skeleton. The bone tree is classified by shape (ClassifyChains: spine, neck, shoulders, arms, legs,
// fingers, tails, other chains), each chain gets the engine's module for it (ControlRigModules: Spine, Neck, Shoulder,
// Arm, Leg, Finger, Tail, Chain) under a Root module, its primary connector is wired to the chain's first bone and its
// secondary connectors resolved by the module's own rules (then by role: an end connector to the chain's end). The rig
// is compiled and proved headless: every required connector resolved, the controls built, the rest pose kept exactly
// when nothing is touched, and each module's controls moving its own bones.

#include "Rig/McpAutoRigActions.h"
#include "Rig/McpAutoRig.h"
#include "Rig/McpModularRig.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EngineWireSubsystem.h"
#include "Safety/McpSafeOperationsAssetSave.h"

#if MCP_HAS_MODULAR_RIG
#include "Domains/Skeleton/SkinWeights/McpSkeletonSkinWeightSource.h"
#include "EditorAssetLibrary.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "ControlRig.h"
#include "ControlRigBlueprintFactory.h"
#include "Engine/SkeletalMesh.h"
#include "ModularRig.h"
#include "ModularRigController.h"
#include "ModularRigRuleManager.h"
#include "ModularRigModel.h"
#include "Rigs/RigHierarchy.h"
#if __has_include("ControlRigBlueprintLegacy.h")
#include "ControlRigBlueprintLegacy.h"
#else
#include "ControlRigBlueprint.h"
#endif
#include "ControlRigBlueprintGeneratedClass.h"
#endif

namespace McpAutoRig
{
#if MCP_HAS_MODULAR_RIG
bool HandleAssembleModularRig(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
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
	if (McpLoadAsset(OutPath))
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s already exists: name a new outputPath (a rig is assembled once, then edited)"), *OutPath), TEXT("ASSET_EXISTS"));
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
	// The rig asset, from the mesh (its hierarchy imported), moved to outputPath.
	UControlRigBlueprint* BP = UControlRigBlueprintFactory::CreateControlRigFromSkeletalMeshOrSkeleton(Mesh, true);
	if (!BP)
	{
		Self.SendAutomationError(Socket, RequestId, TEXT("The engine did not create a Modular Control Rig for the mesh"), TEXT("CREATION_FAILED"));
		return true;
	}
	if (!BP->GetOutermost()->GetName().Equals(OutPath, ESearchCase::IgnoreCase))
	{
		if (UEditorAssetLibrary::RenameAsset(BP->GetPathName(), OutPath))
		{
			if (UControlRigBlueprint* Moved = Cast<UControlRigBlueprint>(McpLoadAsset(OutPath))) BP = Moved;
		}
	}
	UModularRigController* Controller = BP->GetModularRigController();
	URigHierarchy* Hierarchy = BP->GetHierarchy();
	if (!Controller || !Hierarchy)
	{
		Self.SendAutomationError(Socket, RequestId, TEXT("The rig has no modular rig controller (not a Modular Rig on this engine)"), TEXT("NOT_MODULAR"));
		return true;
	}
	TArray<TSharedPtr<FJsonValue>> ModuleRows;
	TArray<FName> ModuleNames;
	FModularAssembly Assembly(Skeleton, BP, Controller, Hierarchy);
	// The root module, on the skeleton's root bone.
	FName RootModule = NAME_None;
	TArray<FString> NotBuilt;
	FString RootWhy;
	if (TSubclassOf<UControlRig> RootClass = LoadModuleClass(TEXT("/ControlRig/Modules/Root.Root"), RootWhy))
	{
		RootModule = Controller->AddModule(TEXT("Root"), RootClass, NAME_None, false);
		BP->RecompileModularRig();
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("module"), RootModule.ToString());
		Row->SetStringField(TEXT("kind"), TEXT("root"));
		Assembly.Wire(RootModule, {0}, Row, 0, {});
		// The root publishes the body's left axis as the mirror axis every side module (legs, arms, shoulders) reads
		// to tell which side it is on, by the sign of its first joint along that axis. It is the side the left-named
		// bones are on; without side names, Forward x Up (the left of a body facing Forward, head Up, in Unreal's
		// left-handed frame). A leftAxis [x, y, z] in the request overrides it.
		FVector3d Left = FVector3d::ZeroVector;
		const TArray<TSharedPtr<FJsonValue>>* LeftIn = nullptr;
		if (Payload->TryGetArrayField(TEXT("leftAxis"), LeftIn) && LeftIn->Num() == 3)
		{
			Left = FVector3d((*LeftIn)[0]->AsNumber(), (*LeftIn)[1]->AsNumber(), (*LeftIn)[2]->AsNumber()).GetSafeNormal();
		}
		else if (bAnatomy)
		{
			double Named = 0.0;
			for (const FBone& B : Skeleton.Bones)
			{
				const FString L = B.Name.ToString().ToLower();
				const int32 S = L.EndsWith(TEXT("_l")) || L.Contains(TEXT("_l_")) || L.Contains(TEXT("left")) ? 1
					: (L.EndsWith(TEXT("_r")) || L.Contains(TEXT("_r_")) || L.Contains(TEXT("right")) ? -1 : 0);
				Named += S * (B.Component.GetLocation() | Anatomy.Lateral);
			}
			Left = FMath::Abs(Named) > 1e-6 ? Anatomy.Lateral * FMath::Sign(Named) : (Anatomy.Forward ^ Anatomy.Up).GetSafeNormal();
		}
		if (!Left.IsNearlyZero())
		{
			const bool bSet = Assembly.SetConfig(RootModule, RootClass, TEXT("Root Module Settings"), TEXT("LeftAxis"), FString::Printf(TEXT("(X=%.6f,Y=%.6f,Z=%.6f)"), Left.X, Left.Y, Left.Z));
			Row->SetArrayField(TEXT("leftAxis"), {MakeShared<FJsonValueNumber>(Left.X), MakeShared<FJsonValueNumber>(Left.Y), MakeShared<FJsonValueNumber>(Left.Z)});
			Row->SetBoolField(TEXT("leftAxisSet"), bSet);
			BP->RecompileModularRig();
		}
		DescribeSettings(RootClass, Row);
		ModuleRows.Add(MakeShared<FJsonValueObject>(Row));
	}
	else
	{
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("kind"), TEXT("root"));
		Row->SetStringField(TEXT("skipped"), RootWhy);
		ModuleRows.Add(MakeShared<FJsonValueObject>(Row));
		NotBuilt.Add(FString::Printf(TEXT("root: %s"), *RootWhy));
	}
	TArray<FName> ChainModule;
	ChainModule.Init(NAME_None, Chains.Num());
	for (int32 K = 0; K < Chains.Num(); ++K)
	{
		const FChain& C = Chains[K];
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("kind"), C.Kind);
		TArray<TSharedPtr<FJsonValue>> Bones;
		for (int32 B : C.Bones) Bones.Add(MakeShared<FJsonValueString>(Skeleton.Bones[B].Name.ToString()));
		Row->SetArrayField(TEXT("bones"), Bones);
		{
			// Each bone's axis toward the next: its child's offset in its own frame (a mirrored skeleton points its
			// right side bones down -X).
			TArray<TSharedPtr<FJsonValue>> Axes;
			for (int32 I = 1; I < C.Bones.Num(); ++I)
			{
				const FVector3d D = Skeleton.Bones[C.Bones[I]].Local.GetLocation().GetSafeNormal();
				Axes.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%.2f %.2f %.2f"), D.X, D.Y, D.Z)));
			}
			Row->SetArrayField(TEXT("childAxes"), Axes);
			TArray<TSharedPtr<FJsonValue>> Ups;
			for (int32 B : C.Bones)
			{
				const FVector3d U = Skeleton.Bones[B].Component.GetRotation().UnrotateVector(bAnatomy ? Anatomy.Up : FVector3d::ZAxisVector);
				Ups.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%.2f %.2f %.2f"), U.X, U.Y, U.Z)));
			}
			Row->SetArrayField(TEXT("upLocal"), Ups);
		}
		FString Why;
		const TSubclassOf<UControlRig> Class = LoadModuleClass(ModuleAssetFor(C.Kind), Why);
		if (!Class)
		{
			Row->SetStringField(TEXT("skipped"), Why);
			ModuleRows.Add(MakeShared<FJsonValueObject>(Row));
			NotBuilt.Add(FString::Printf(TEXT("%s from %s: %s"), *C.Kind, *Skeleton.Bones[C.Bones[0]].Name.ToString(), *Why));
			continue;
		}
		const FName Parent = C.Parent != INDEX_NONE && ChainModule[C.Parent] != NAME_None ? ChainModule[C.Parent] : RootModule;
		const FString Wanted = FString::Printf(TEXT("%s_%s"), *C.Kind, *Skeleton.Bones[C.Bones[0]].Name.ToString());
		const FName Module = Controller->AddModule(FName(*Wanted), Class, Parent, false);
		if (Module.IsNone())
		{
			Row->SetStringField(TEXT("skipped"), TEXT("the controller refused the module"));
			ModuleRows.Add(MakeShared<FJsonValueObject>(Row));
			NotBuilt.Add(FString::Printf(TEXT("%s from %s: the controller refused the module"), *C.Kind, *Skeleton.Bones[C.Bones[0]].Name.ToString()));
			continue;
		}
		ChainModule[K] = Module;
		ModuleNames.Add(Module);
		Row->SetStringField(TEXT("module"), Module.ToString());
		// The connectors resolve against the module's live instance, which the rig only builds on a recompile (the
		// editor recompiles after each module it adds).
		BP->RecompileModularRig();
		// What the chain's start is called on a parent module's socket.
		TArray<FString> Aliases{Skeleton.Bones[C.Bones[0]].Name.ToString()};
		const bool bFrontLeg = (C.Kind == TEXT("leg") || C.Kind == TEXT("hindleg")) && C.Parent != INDEX_NONE && Chains[C.Parent].Kind.Contains(TEXT("spine"))
			&& Chains[C.Parent].Bones.Last() == Skeleton.Bones[C.Bones[0]].Parent;
		if (C.Kind == TEXT("shoulder") || C.Kind == TEXT("arm") || bFrontLeg) Aliases.Add(TEXT("shoulder"));
		else if ((C.Kind == TEXT("leg") || C.Kind == TEXT("hindleg")) && !(C.Parent != INDEX_NONE && Chains[C.Parent].Kind == TEXT("shoulder"))) Aliases.Add(TEXT("thigh"));
		else if (C.Kind.Contains(TEXT("neck"))) Aliases.Add(TEXT("neck"));
		Assembly.Wire(Module, C.Bones, Row, C.Side, Aliases);
		Assembly.Calibrate(Module, Class, C, Row);
		Assembly.ApplyOverrides(Payload, Module, Class, C.Kind, Row);
		DescribeSettings(Class, Row);
		ModuleRows.Add(MakeShared<FJsonValueObject>(Row));
	}
	BP->RecompileModularRig();
	int32 Controls = 0;
	const TSharedPtr<FJsonObject> Proof = ProveModularRig(BP, Skeleton, Chains, ChainModule, NotBuilt, Assembly.Required, Assembly.Unresolved, Controls);
	bool bSave = true;
	Payload->TryGetBoolField(TEXT("save"), bSave);
	const bool bSaved = bSave && McpSafeAssetSave(BP);
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("assetPath"), BP->GetPathName());
	Result->SetStringField(TEXT("skeletalMeshPath"), Mesh->GetPathName());
	Result->SetArrayField(TEXT("modules"), ModuleRows);
	Result->SetNumberField(TEXT("chains"), Chains.Num());
	Result->SetObjectField(TEXT("proof"), Proof);
	Result->SetStringField(TEXT("verdict"), Proof->GetStringField(TEXT("verdict")));
	Result->SetBoolField(TEXT("saved"), bSaved);
	Self.SendAutomationResponse(Socket, RequestId, true,
		FString::Printf(TEXT("Modular rig %s: %d modules over %d chains, %d controls; %s"), *BP->GetName(), ModuleNames.Num() + (RootModule.IsNone() ? 0 : 1), Chains.Num(), Controls,
			*Proof->GetStringField(TEXT("verdict"))),
		Result);
	return true;
}
#else
bool HandleAssembleModularRig(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Self.SendAutomationError(Socket, RequestId, TEXT("assemble_modular_rig needs Modular Control Rig (UE 5.6 and later with the Control Rig plugin)"), TEXT("NOT_SUPPORTED"));
	return true;
}
#endif
} // namespace McpAutoRig