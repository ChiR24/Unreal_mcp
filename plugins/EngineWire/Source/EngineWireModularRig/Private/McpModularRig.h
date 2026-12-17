// Copyright (c) 2025 EngineWire Contributors
#pragma once

// assemble_modular_rig's pieces, in the EngineWireModularRig module (the only one linking Control Rig's modular rig
// controller): the assembly (McpModularAssemble), the rig asset made and discarded (McpModularCreate), the modules wired
// to their chains (McpModularWire, McpModularParent), their settings calibrated against the reference pose
// (McpModularCalibrate), and the headless proof of the built rig (McpModularProof).

#include "CoreMinimal.h"
#include "McpRigSolvers.h"

#if MCP_HAS_MODULAR_RIG
#include "ControlRig.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "ModularRig.h"
#include "ModularRigController.h"
#if MCP_HAS_MODULAR_RIG_MODULE_ASSET
#include "ControlRigAssetReference.h"
#endif
#include "ModularRigModel.h"
#include "ModularRigRuleManager.h"
#include "Rigs/RigHierarchy.h"
#if __has_include("ControlRigBlueprintLegacy.h")
#include "ControlRigBlueprintLegacy.h"
#else
#include "ControlRigBlueprint.h"
#endif
#include "ControlRigBlueprintGeneratedClass.h"

class FJsonObject;

namespace McpModularRig
{
using McpRig::FBone;
using McpRig::FChain;
using McpRig::FSkeleton;

/** Adds a module of the rig class under Parent, without an undo step of its own (the assembly makes one). */
inline FName McpAddRigModule(UModularRigController* Controller, const FName& Name, TSubclassOf<UControlRig> Class, const FName& Parent)
{
#if MCP_HAS_MODULAR_RIG_MODULE_ASSET
	return Controller->AddModuleFromAssetReference(Name, FControlRigAssetStrongReference(Class), Parent, false);
#else
	return Controller->AddModule(Name, Class, Parent, false);
#endif
}

/** The hierarchy's controls, in storage order. */
inline TArray<FRigControlElement*> McpRigControls(const URigHierarchy* Hierarchy)
{
#if MCP_HAS_RIG_HIERARCHY_ELEMENT_ARRAYS
	return Hierarchy->GetControlElements();
#else
	return Hierarchy->GetControls();
#endif
}

/** The hierarchy's bones, in storage order. */
inline TArray<FRigBoneElement*> McpRigBones(const URigHierarchy* Hierarchy)
{
#if MCP_HAS_RIG_HIERARCHY_ELEMENT_ARRAYS
	return Hierarchy->GetBoneElements();
#else
	return Hierarchy->GetBones();
#endif
}

/** A control's animation type (an animation control, a channel, a visual cue ...). */
inline ERigControlAnimationType McpControlAnimationType(const URigHierarchy* Hierarchy, const FRigControlElement* Control)
{
#if MCP_HAS_RIG_CONTROL_SETTINGS_TOPOLOGY
	return Hierarchy->GetControlSettingsTopology(Control).AnimationType;
#else
	return Control->Settings.AnimationType;
#endif
}

/** A control's value type (transform, rotator, position, float ...). */
inline ERigControlType McpControlType(const URigHierarchy* Hierarchy, const FRigControlElement* Control)
{
#if MCP_HAS_RIG_CONTROL_SETTINGS_TOPOLOGY
	return Hierarchy->GetControlSettingsTopology(Control).ControlType;
#else
	return Control->Settings.ControlType;
#endif
}

/** The engine's module asset for a chain kind. */
const TCHAR* ModuleAssetFor(const FString& Kind);
/** The module asset's class; none, with why in OutWhy, when the asset is missing or its graph does not compile. */
TSubclassOf<UControlRig> LoadModuleClass(const FString& Path, FString& OutWhy);
/** A connector's own name, without its module's path. */
FString ConnectorName(const FRigElementKey& Key);
/** The side of the body a name says: -1 left, 1 right, 0 neither. */
int32 RigSideOfName(const FString& Name);
/** The module's public settings (its instance-editable variables) and their default values, into Row. */
void DescribeSettings(UClass* Class, const TSharedPtr<FJsonObject>& Row);

/** One module being wired: its chain, its row, and its live instance the connectors resolve against. */
struct FWireAt
{
	FName Module;
	const TArray<int32>* Bones = nullptr;
	TSharedPtr<FJsonObject> Row;
	TArray<FString> Aliases;
	UModularRig* Live = nullptr;
	URigHierarchy* LiveHierarchy = nullptr;
	UModularRigRuleManager* Rules = nullptr;
	const FRigModuleInstance* Instance = nullptr;
	TSet<FName> ChainBones;
	TArray<FName> Above; // the chain's ancestors, nearest first
	int32 Side = 0;
};

/** The rig being assembled, and what the modules wired so far tell the next. */
struct FModularAssembly
{
	FModularAssembly(const FSkeleton& InSkeleton, UControlRigBlueprint* InBP, UModularRigController* InController, URigHierarchy* InHierarchy)
		: Skeleton(InSkeleton), BP(InBP), Controller(InController), Hierarchy(InHierarchy)
	{
	}

	const FSkeleton& Skeleton;
	UControlRigBlueprint* BP = nullptr;
	UModularRigController* Controller = nullptr;
	URigHierarchy* Hierarchy = nullptr;
	TMap<FString, TSet<FName>> BonesOfModule; // what each wired module's chain holds, for parent controls
	TMap<FString, int32> SideOfModule;        // and its side of the body
	FRigElementKey ParentConnector;           // the last wired module's parent control connector
	TArray<FRigElementKey> ParentCandidates;  // and the controls it could take, best first, for the calibration
	int32 Required = 0, Unresolved = 0;

	/** Wires a module to its chain. The connectors resolve by the module's own rules (type, tag, child-of-primary)
	 *  against its live instance: the rig the controller itself validates against, the one being debugged, else the
	 *  generated class's default object. Answers the module's primary and required connectors left without a target
	 *  (a primary also when the controller refused the element picked for it): such a module cannot construct. */
	TArray<FString> Wire(FName Module, const TArray<int32>& Bones, const TSharedPtr<FJsonObject>& Row, int32 Side, const TArray<FString>& Aliases);
	/** Sets one of a module's settings: a variable, or a member of a struct variable (Variable->Member, by the member's
	 *  authored name), from its value as text. */
	bool SetConfig(FName Module, UClass* Class, const FString& Variable, const FString& Member, const FString& Value);
	/** Settings measured from the skeleton, each kept only where it brings the untouched rig closer to the reference pose,
	 *  judged on a fresh rig over the bones the chain carries; the parent control chosen the same way. */
	void Calibrate(FName Module, UClass* Class, const FChain& C, const TSharedPtr<FJsonObject>& Row);
	/** Settings the request gives for this kind of module (moduleSettings {kind: {variable or variable->member: value}}),
	 *  applied after the calibrated ones so they win. */
	void ApplyOverrides(const TSharedPtr<FJsonObject>& Payload, FName Module, UClass* Class, const FString& Kind, const TSharedPtr<FJsonObject>& Row);

private:
	bool WirePrimary(const FWireAt& W, const FRigElementKey& Key);
	void WireByRole(const FWireAt& W, const TArray<FRigElementKey>& Secondary);
	void WireParent(const FWireAt& W, const TArray<FRigElementKey>& Secondary);
	TArray<FString> ConnectorRows(const FWireAt& W, const TArray<FRigElementKey>& Connectors);
};

/** The blueprint's modular rig model (its modules and their connections). */
FModularRigModel& ModularRigModelOf(UControlRigBlueprint* Blueprint);
/** The module classes the rig needs (the root's and each chain kind's), by kind, loaded before anything is made; false
 *  with OutWhy naming each kind whose module asset is missing or does not compile. */
bool LoadModuleClasses(const TArray<FChain>& Chains, TMap<FString, TSubclassOf<UControlRig>>& OutClasses, FString& OutWhy);
/** A new, empty Modular Control Rig at OutPath holding the mesh's bones and curves; null with OutError and OutCode (and
 *  nothing left at OutPath) when the engine does not make one there. */
UControlRigBlueprint* CreateRigAt(USkeletalMesh* Mesh, const FString& OutPath, FString& OutError, FString& OutCode);
/** Takes a rig this assembly made, never saved, out of its package so nothing is left at its path; answers the
 *  sentence that says so, for the reply. */
FString DiscardRig(UControlRigBlueprint* BP);

/** assemble_modular_rig past the Character pack's reading of the mesh: every module class loaded, then the rig asset
 *  made at In.OutPath, a root module and one module per chain wired, calibrated and set from the request, then proved
 *  and saved. A module whose connectors do not resolve is taken out with the modules under it; a rig the proof finds
 *  short of modules, connectors or controls is discarded, false with its result (ASSEMBLY_INCOMPLETE). */
bool Assemble(const McpRig::FModularRigRequest& In, McpRig::FModularRigResult& Out);

/** The headless proof on a fresh instance: every module built (the root and one per chain; NotBuilt says why each
 *  missing one is), connectors resolved, controls built, the rest pose held untouched, and each module's controls
 *  moving its own bones. */
TSharedPtr<FJsonObject> ProveModularRig(UControlRigBlueprint* BP, const FSkeleton& Skeleton, const TArray<FChain>& Chains, const TArray<FName>& ChainModule,
	const TArray<FString>& NotBuilt, int32 Required, int32 Unresolved, int32& OutControls);
} // namespace McpModularRig
#endif
