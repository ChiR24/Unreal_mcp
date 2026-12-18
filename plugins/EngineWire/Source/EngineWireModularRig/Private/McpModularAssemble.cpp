// Copyright (c) 2025 EngineWire Contributors
//
// assemble_modular_rig's Control Rig half, past the Character pack's reading of the mesh (its skeleton and the chains
// found in it, McpAutoRigModular): every module class the rig needs loaded first, the rig asset then made at outputPath
// (McpModularCreate), the Root module on the skeleton's root bone, each chain given the engine's module for it
// (ControlRigModules: Spine, Neck, Shoulder, Arm, Leg, Finger, Tail, Chain), its connectors wired, its settings
// calibrated and set from the request, then the rig compiled, proved headless and saved, or discarded when the proof
// finds it short of modules, connectors or controls.

#include "McpModularRig.h"

#if MCP_HAS_MODULAR_RIG
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/SkeletalMesh.h"
#include "Safety/McpSafeOperationsAssetSave.h"

namespace McpModularRig
{
namespace
{
// The body's left axis, which the root publishes as the mirror axis every side module (legs, arms, shoulders) reads to
// tell which side it is on, by the sign of its first joint along that axis. It is the side the left-named bones are on;
// without side names, Forward x Up (the left of a body facing Forward, head Up, in Unreal's left-handed frame). A
// leftAxis [x, y, z] in the request overrides it. Zero when neither the request nor the body gives one.
FVector3d McpModularLeftAxis(const McpRig::FModularRigRequest& In)
{
	const TArray<TSharedPtr<FJsonValue>>* LeftIn = nullptr;
	if (In.Payload->TryGetArrayField(TEXT("leftAxis"), LeftIn) && LeftIn->Num() == 3)
	{
		return FVector3d((*LeftIn)[0]->AsNumber(), (*LeftIn)[1]->AsNumber(), (*LeftIn)[2]->AsNumber()).GetSafeNormal();
	}
	if (!In.bAnatomy) return FVector3d::ZeroVector;
	double Named = 0.0;
	for (const FBone& B : In.Skeleton.Bones)
	{
		const FString L = B.Name.ToString().ToLower();
		const int32 S = L.EndsWith(TEXT("_l")) || L.Contains(TEXT("_l_")) || L.Contains(TEXT("left")) ? 1
			: (L.EndsWith(TEXT("_r")) || L.Contains(TEXT("_r_")) || L.Contains(TEXT("right")) ? -1 : 0);
		Named += S * (B.Component.GetLocation() | In.Lateral);
	}
	return FMath::Abs(Named) > 1e-6 ? In.Lateral * FMath::Sign(Named) : (In.Forward ^ In.Up).GetSafeNormal();
}

// The proof's rules a rig cannot stand without (every module built, its connectors resolved, controls made), each
// failed one with its text.
TArray<FString> McpModularStructuralFailures(const TSharedPtr<FJsonObject>& Proof)
{
	TArray<FString> Failed;
	const TSharedPtr<FJsonObject>* Rules = nullptr;
	if (!Proof->TryGetObjectField(TEXT("rules"), Rules)) return Failed;
	for (const TCHAR* Name : {TEXT("modules"), TEXT("connectors"), TEXT("controls")})
	{
		const TSharedPtr<FJsonObject>* Rule = nullptr;
		if ((*Rules)->TryGetObjectField(Name, Rule) && (*Rule)->GetNumberField(TEXT("failed")) > 0)
		{
			Failed.Add(FString::Printf(TEXT("%s: %s"), Name, *(*Rule)->GetStringField(TEXT("text"))));
		}
	}
	return Failed;
}
} // namespace

bool Assemble(const McpRig::FModularRigRequest& In, McpRig::FModularRigResult& Out)
{
	USkeletalMesh* Mesh = In.Mesh;
	const FSkeleton& Skeleton = In.Skeleton;
	const TArray<FChain>& Chains = In.Chains;
	const TSharedPtr<FJsonObject>& Payload = In.Payload;
	// Every module class first: a module asset this engine install lacks, or one that does not compile, refuses the
	// request before anything is made.
	TMap<FString, TSubclassOf<UControlRig>> Classes;
	FString MissingWhy;
	if (!LoadModuleClasses(Chains, Classes, MissingWhy))
	{
		Out.Error = FString::Printf(TEXT("This engine install lacks Control Rig module content the rig for %s needs (%s). Nothing was created."), *Mesh->GetName(), *MissingWhy);
		Out.Code = TEXT("CONTENT_MISSING");
		return false;
	}
	UControlRigBlueprint* BP = CreateRigAt(Mesh, In.OutPath, Out.Error, Out.Code);
	if (!BP) return false;
	UModularRigController* Controller = BP->GetModularRigController();
	TArray<TSharedPtr<FJsonValue>> ModuleRows;
	TArray<FName> ModuleNames;
	FModularAssembly Assembly(Skeleton, BP, Controller, BP->GetHierarchy());
	TArray<FString> NotBuilt;
	auto LabelOf = [&Skeleton, &Chains](int32 K)
	{
		return K == INDEX_NONE ? FString(TEXT("root")) : FString::Printf(TEXT("%s from %s"), *Chains[K].Kind, *Skeleton.Bones[Chains[K].Bones[0]].Name.ToString());
	};
	// A module left out: its row says why, and so does the proof's modules rule.
	auto Skip = [&ModuleRows, &NotBuilt](const TSharedPtr<FJsonObject>& Row, const FString& Label, const FString& Why)
	{
		Row->RemoveField(TEXT("module"));
		Row->SetStringField(TEXT("skipped"), Why);
		ModuleRows.Add(MakeShared<FJsonValueObject>(Row));
		NotBuilt.Add(FString::Printf(TEXT("%s: %s"), *Label, *Why));
	};
	// A module whose primary or required connectors found no target cannot construct, so it comes out again, with any
	// module under it (DeleteModule takes the children; 5.8's answers false even when it deleted, so it is not read).
	auto TakeOut = [BP, Controller, &Assembly](FName Module, const TArray<FString>& Unbound)
	{
		Controller->DeleteModule(Module, false);
		Assembly.BonesOfModule.Remove(Module.ToString());
		Assembly.SideOfModule.Remove(Module.ToString());
		BP->RecompileModularRig();
		return FString::Printf(TEXT("its connectors %s found no target, so it was taken out"), *FString::Join(Unbound, TEXT(", ")));
	};
	// The root module, on the skeleton's root bone.
	const TSubclassOf<UControlRig> RootClass = Classes.FindRef(TEXT("root"));
	FName RootModule = McpAddRigModule(Controller, TEXT("Root"), RootClass, NAME_None);
	{
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("module"), RootModule.ToString());
		Row->SetStringField(TEXT("kind"), TEXT("root"));
		BP->RecompileModularRig();
		const TArray<FString> Unbound = RootModule.IsNone() ? TArray<FString>() : Assembly.Wire(RootModule, {0}, Row, 0, {});
		if (RootModule.IsNone() || Unbound.Num())
		{
			Skip(Row, LabelOf(INDEX_NONE), RootModule.IsNone() ? FString(TEXT("the controller refused the module")) : TakeOut(RootModule, Unbound));
			RootModule = NAME_None;
		}
		else
		{
			const FVector3d Left = McpModularLeftAxis(In);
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
				const FVector3d U = Skeleton.Bones[B].Component.GetRotation().UnrotateVector(In.bAnatomy ? In.Up : FVector3d::ZAxisVector);
				Ups.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%.2f %.2f %.2f"), U.X, U.Y, U.Z)));
			}
			Row->SetArrayField(TEXT("upLocal"), Ups);
		}
		// A chain hangs from its parent chain's module, a top chain from the root. A parent chain comes before its
		// children, so one whose module was left out leaves its children nothing to hang from.
		const FName Parent = C.Parent != INDEX_NONE ? ChainModule[C.Parent] : RootModule;
		if (Parent.IsNone())
		{
			Skip(Row, LabelOf(K), FString::Printf(TEXT("the module it hangs from (%s) was not built"), *LabelOf(C.Parent)));
			continue;
		}
		const TSubclassOf<UControlRig> Class = Classes.FindRef(C.Kind);
		const FString Wanted = FString::Printf(TEXT("%s_%s"), *C.Kind, *Skeleton.Bones[C.Bones[0]].Name.ToString());
		const FName Module = McpAddRigModule(Controller, FName(*Wanted), Class, Parent);
		if (Module.IsNone())
		{
			Skip(Row, LabelOf(K), TEXT("the controller refused the module"));
			continue;
		}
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
		const TArray<FString> Unbound = Assembly.Wire(Module, C.Bones, Row, C.Side, Aliases);
		if (Unbound.Num())
		{
			Skip(Row, LabelOf(K), TakeOut(Module, Unbound));
			continue;
		}
		ChainModule[K] = Module;
		ModuleNames.Add(Module);
		Assembly.Calibrate(Module, Class, C, Row);
		Assembly.ApplyOverrides(Payload, Module, Class, C.Kind, Row);
		DescribeSettings(Class, Row);
		ModuleRows.Add(MakeShared<FJsonValueObject>(Row));
	}
	BP->RecompileModularRig();
	int32 Controls = 0;
	const TSharedPtr<FJsonObject> Proof = ProveModularRig(BP, Skeleton, Chains, ChainModule, NotBuilt, Assembly.Required, Assembly.Unresolved, Controls);
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("skeletalMeshPath"), Mesh->GetPathName());
	Result->SetArrayField(TEXT("modules"), ModuleRows);
	Result->SetNumberField(TEXT("chains"), Chains.Num());
	Result->SetObjectField(TEXT("proof"), Proof);
	Result->SetStringField(TEXT("verdict"), Proof->GetStringField(TEXT("verdict")));
	Out.Result = Result;
	// A rig short of a module, a connector or its controls is not kept: it is discarded, and its rows and proof go back
	// as the error's detail. The pose and drive rules judge a whole rig, which is saved with their verdict.
	const TArray<FString> Short = McpModularStructuralFailures(Proof);
	if (Short.Num())
	{
		Result->SetBoolField(TEXT("saved"), false);
		Out.Error = FString::Printf(TEXT("The modular rig for %s did not come out whole (%s). %s"), *Mesh->GetName(), *FString::Join(Short, TEXT("; ")), *DiscardRig(BP));
		Out.Code = TEXT("ASSEMBLY_INCOMPLETE");
		return false;
	}
	bool bSave = true;
	Payload->TryGetBoolField(TEXT("save"), bSave);
	const bool bSaved = bSave && McpSafeOperations::McpSafeAssetSave(BP);
	Result->SetStringField(TEXT("assetPath"), BP->GetPathName());
	Result->SetBoolField(TEXT("saved"), bSaved);
	Out.Message = FString::Printf(TEXT("Modular rig %s: %d modules over %d chains, %d controls; %s"), *BP->GetName(), ModuleNames.Num() + 1, Chains.Num(), Controls,
		*Proof->GetStringField(TEXT("verdict")));
	return true;
}
} // namespace McpModularRig
#endif
