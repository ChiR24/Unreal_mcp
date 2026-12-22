// Copyright (c) 2025 EngineWire Contributors

// assemble_modular_rig's rig asset: the module classes it needs loaded before anything is made, the empty rig made
// straight at outputPath with the mesh's bones and curves, and the rig discarded again when the assembly cannot finish
// it, so a failed request leaves nothing at outputPath and the same request can be sent again.

#include "McpModularRig.h"

#if MCP_HAS_MODULAR_RIG
#include "Animation/Skeleton.h"
#include "ControlRigBlueprintFactory.h"
#include "CoreGlobals.h"
#include "Engine/SkeletalMesh.h"
#include "ObjectTools.h"
#include "Rigs/RigHierarchyController.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace McpModularRig
{
bool LoadModuleClasses(const TArray<FChain>& Chains, TMap<FString, TSubclassOf<UControlRig>>& OutClasses, FString& OutWhy)
{
	TArray<FString> Kinds{TEXT("root")};
	for (const FChain& C : Chains) Kinds.AddUnique(C.Kind);
	TArray<FString> Missing;
	for (const FString& Kind : Kinds)
	{
		FString Why;
		if (const TSubclassOf<UControlRig> Class = LoadModuleClass(ModuleAssetFor(Kind), Why)) OutClasses.Add(Kind, Class);
		else Missing.Add(FString::Printf(TEXT("%s: %s"), *Kind, *Why));
	}
	OutWhy = FString::Join(Missing, TEXT("; "));
	return Missing.IsEmpty();
}

UControlRigBlueprint* CreateRigAt(USkeletalMesh* Mesh, const FString& OutPath, FString& OutError, FString& OutCode)
{
	UControlRigBlueprint* BP = UControlRigBlueprintFactory::CreateNewControlRigAsset(OutPath, true);
	if (!BP)
	{
		OutError = FString::Printf(TEXT("The engine did not create a Modular Control Rig at %s. Nothing was created."), *OutPath);
		OutCode = TEXT("CREATION_FAILED");
		return nullptr;
	}
	// The engine takes the next free name when the one asked is taken, or sanitizes it: the rig then is not where the
	// request said, so it is not kept.
	if (!BP->GetOutermost()->GetName().Equals(OutPath, ESearchCase::IgnoreCase))
	{
		const FString Made = BP->GetOutermost()->GetName();
		OutError = FString::Printf(TEXT("The engine made the rig at %s rather than %s. %s"), *Made, *OutPath, *DiscardRig(BP));
		OutCode = TEXT("CREATION_FAILED");
		return nullptr;
	}
	URigHierarchyController* Import = BP->GetHierarchyController();
	if (!BP->GetModularRigController() || !Import)
	{
		OutError = FString::Printf(TEXT("The rig has no modular rig controller (not a Modular Rig on this engine). %s"), *DiscardRig(BP));
		OutCode = TEXT("NOT_MODULAR");
		return nullptr;
	}
	// The mesh's bones and curves, and the skeleton they came from, as the editor's Create Control Rig on a mesh sets
	// them (FControlRigBlueprintActions::CreateControlRigFromSkeletalMeshOrSkeleton): Sequencer offers a rig for a
	// skeleton by its SourceHierarchyImport tag. Those two fields are private on 5.8's blueprint class, so they are
	// set through its reflected properties.
	Import->ImportBones(Mesh->GetRefSkeleton(), NAME_None, false, false, false, false);
	Import->ImportCurvesFromSkeletalMesh(Mesh, NAME_None, false, false);
	for (const TCHAR* Field : {TEXT("SourceHierarchyImport"), TEXT("SourceCurveImport")})
	{
		if (const FSoftObjectProperty* Source = FindFProperty<FSoftObjectProperty>(BP->GetClass(), Field)) Source->SetObjectPropertyValue_InContainer(BP, Mesh->GetSkeleton());
	}
	BP->PropagateHierarchyFromBPToInstances();
	BP->SetPreviewMesh(Mesh);
	// The factory adds the project's default root module (ControlRigSettings DefaultRootModule) to every new modular
	// rig. The assembly adds and wires its own root, so that one would stay unwired and log an unresolved connector on
	// every construction. DeleteModule's answer is not read: 5.8's returns false even when it deleted.
	FModularRigModel& Model = ModularRigModelOf(BP);
	for (int32 Left = Model.Modules.Num(); Left > 0 && Model.Modules.Num() > 0; --Left)
	{
		const FName First = Model.Modules[0].Name; // a copy: the delete removes the element it was read from
		BP->GetModularRigController()->DeleteModule(First, false);
	}
	return BP;
}

FString DiscardRig(UControlRigBlueprint* BP)
{
	UPackage* Package = BP->GetOutermost();
	const FString Path = Package->GetName();
	{
		// Without the reference check the engine refuses only when an editor system vetoes the delete, and says so in
		// a message dialog, which closes by itself only while unattended.
		TGuardValue<bool> Unattended(GIsRunningUnattendedScript, true);
		if (!ObjectTools::DeleteSingleObject(BP, false))
		{
			return FString::Printf(TEXT("The editor refused to delete the rig, so it remains at %s, unsaved."), *Path);
		}
	}
	// The generated classes live in the package beside the blueprint; they leave it as the editor's force delete moves
	// them, and the blueprint moves out after them, so the path is free for the next request.
	BP->RemoveGeneratedClasses();
	BP->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
	// Never saved and now empty: nothing for a later save to write.
	Package->SetDirtyFlag(false);
	return FString::Printf(TEXT("The rig was discarded; nothing remains at %s."), *Path);
}
} // namespace McpModularRig
#endif
