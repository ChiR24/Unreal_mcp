// Copyright (c) 2025 EngineWire Contributors
//
// Seated agents as navmesh obstacles for plan_crowd_schedule: a seated agent stands on the line the navmesh path hugs
// along a bench or counter, and a walker heading past it was pinned there between the bench and the sitter. Each agent
// Blueprint gets an obstacle Blueprint beside it (a nav modifier, Null area, its capsule's size; one per agent, as two
// crowds of differently sized agents need two) that FollowCrowdSchedule spawns where the agent settles and destroys
// before its next move; the level's navmesh must rebuild modifiers at runtime for that.
// A component on the agent itself would cut holes in the editor's navmesh too, round agents waiting at home.

#include "Crowd/McpCrowd.h"

#include "Components/CapsuleComponent.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SCS_Node.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Blueprints/McpScsLookup.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Character.h"
#include "Common/McpActorStore.h"
#include "K2Node_FunctionEntry.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "NavAreas/NavArea_Null.h"
#include "Safety/McpSafeOperations.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
#include "NavModifierComponent.h"
#include "NavigationData.h"
#include "AbstractNavData.h"

namespace McpCrowd
{
FString SeatObstaclePath(const FString& AgentPath)
{
	return FPackageName::ObjectPathToPackageName(AgentPath) + TEXT("_Obstacle");
}

bool HoldsOnlySeatObstacle(const UBlueprint* Blueprint)
{
	if (!Blueprint || Blueprint->ParentClass != AActor::StaticClass() || !Blueprint->SimpleConstructionScript
		|| Blueprint->NewVariables.Num() > 0 || Blueprint->MacroGraphs.Num() > 0 || Blueprint->DelegateSignatureGraphs.Num() > 0
		|| Blueprint->ImplementedInterfaces.Num() > 0 || Blueprint->Timelines.Num() > 0)
	{
		return false;
	}
	// Components: the CrowdObstacle nav modifier, and the scene root every Actor Blueprint is given while it has none. The
	// modifier is the engine's own class, as the obstacle is made with: a project's subclass of it is the project's.
	const USimpleConstructionScript* SCS = Blueprint->SimpleConstructionScript;
	const USCS_Node* SceneRoot = SCS->GetDefaultSceneRootNode();
	for (const USCS_Node* Node : SCS->GetAllNodes())
	{
		const bool bObstacle = Node && Node->GetVariableName() == TEXT("CrowdObstacle")
			&& Node->ComponentClass.Get() == UNavModifierComponent::StaticClass();
		if (Node != SceneRoot && !bObstacle)
		{
			return false;
		}
	}
	// Graphs: only the event graph's placeholder events (the greyed-out BeginPlay, Tick and overlap a new Blueprint
	// shows) and the construction script's entry.
	for (const UEdGraph* Graph : Blueprint->UbergraphPages)
	{
		if (!Graph)
		{
			continue;
		}
		for (const UEdGraphNode* Node : Graph->Nodes)
		{
			if (Node && !Node->IsAutomaticallyPlacedGhostNode())
			{
				return false;
			}
		}
	}
	for (const UEdGraph* Graph : Blueprint->FunctionGraphs)
	{
		if (!Graph || Graph->GetFName() != UEdGraphSchema_K2::FN_UserConstructionScript)
		{
			return false;
		}
		for (const UEdGraphNode* Node : Graph->Nodes)
		{
			if (Node && !Node->IsA<UK2Node_FunctionEntry>())
			{
				return false;
			}
		}
	}
	return true;
}

namespace
{
/** The CrowdObstacle node of an obstacle Blueprint: the engine's own nav modifier class, as the obstacle is made with. */
USCS_Node* CrowdObstacleNode(const UBlueprint* Blueprint)
{
	USCS_Node* Node = Blueprint && Blueprint->SimpleConstructionScript ? FindScsNodeByName(Blueprint->SimpleConstructionScript, TEXT("CrowdObstacle")) : nullptr;
	return Node && Node->ComponentClass.Get() == UNavModifierComponent::StaticClass() ? Node : nullptr;
}

/** What is at Path (an asset or object path), loaded when it is on disk; null when nothing is. */
UObject* ExistingAt(const FString& Path)
{
	const FString PackageName = Path.Contains(TEXT(".")) ? FPackageName::ObjectPathToPackageName(Path) : Path;
	if (!FPackageName::IsValidLongPackageName(PackageName))
	{
		return nullptr;
	}
	const FString ObjectPath = PackageName + TEXT(".") + FPackageName::GetLongPackageAssetName(PackageName);
	UObject* Existing = FindObject<UObject>(nullptr, *ObjectPath);
	return Existing || !FPackageName::DoesPackageExist(PackageName) ? Existing : LoadObject<UObject>(nullptr, *ObjectPath);
}
} // namespace

bool IsSeatObstacle(const UBlueprint* Blueprint)
{
	return HoldsOnlySeatObstacle(Blueprint) && CrowdObstacleNode(Blueprint);
}

bool IsSeatObstacleAt(const FString& Path)
{
	return IsSeatObstacle(Cast<UBlueprint>(ExistingAt(Path)));
}

bool CheckSeatObstacle(const UBlueprint* Agent, FString& Code, FString& Error)
{
	const FString Path = SeatObstaclePath(Agent->GetPathName());
	if (McpSafeOperations::IsEngineContentPackage(Path) || !McpCapabilityPrincipal::ActiveRequestPermitsPath(Path))
	{
		Code = TEXT("INVALID_ARGUMENT");
		Error = FString::Printf(TEXT("%s, where %s's seat obstacle is kept, is engine content or outside the caller's allowed paths: "
			"keep the agent Blueprint in a /Game folder you may write. Nothing was changed."), *Path, *Agent->GetName());
		return false;
	}
	const FString ObjectPath = Path + TEXT(".") + FPackageName::GetLongPackageAssetName(Path);
	const bool bOnDisk = FPackageName::DoesPackageExist(Path);
	const UObject* Existing = FindObject<UObject>(nullptr, *ObjectPath);
	if (!Existing && bOnDisk)
	{
		Existing = LoadObject<UObject>(nullptr, *ObjectPath);
	}
	// What sits there is the project's own unless it holds nothing but a seat obstacle: it is never taken over, given a
	// nav modifier and saved, or spawned where agents sit.
	if ((Existing || bOnDisk) && !HoldsOnlySeatObstacle(Cast<UBlueprint>(Existing)))
	{
		Code = TEXT("ASSET_EXISTS");
		Error = FString::Printf(TEXT("%s, where %s's seat obstacle is kept, is already another asset (a seat obstacle is an Actor "
			"Blueprint with nothing but a CrowdObstacle nav modifier). It is left as it is and nothing was changed: rename or move "
			"that asset, or keep the agent Blueprint in another folder."), *Path, *Agent->GetName());
		return false;
	}
	return true;
}

UBlueprint* SeatObstacleBlueprint(const UBlueprint* Agent, FString& Error, FSeatObstacleBefore* Before)
{
	FSeatObstacleBefore Unused;
	FSeatObstacleBefore& Was = Before ? *Before : Unused;
	const ACharacter* Default = Agent && Agent->GeneratedClass ? Cast<ACharacter>(Agent->GeneratedClass->GetDefaultObject()) : nullptr;
	const FString Path = Default ? SeatObstaclePath(Agent->GetPathName()) : FString();
	FString Code;
	if (Default && !CheckSeatObstacle(Agent, Code, Error))
	{
		return nullptr;
	}
	const bool bThere = Default && ExistingAt(Path);
	UBlueprint* Obstacle = Default ? McpActorStore::ActorBlueprint(Path, TEXT("a seated agent's nav obstacle"), Error) : nullptr;
	USimpleConstructionScript* SCS = Obstacle ? Obstacle->SimpleConstructionScript : nullptr;
	if (!SCS)
	{
		Error = Default ? Error : FString(TEXT("The agent Blueprint is no Character."));
		return nullptr;
	}
	Was.Obstacle = Obstacle;
	Was.bMade = !bThere;
	USCS_Node* Node = CrowdObstacleNode(Obstacle);
	if (const UNavModifierComponent* Had = Node ? Cast<UNavModifierComponent>(Node->ComponentTemplate) : nullptr)
	{
		Was.bHadModifier = true;
		Was.Extent = Had->FailsafeExtent;
		Was.Area = Had->AreaClass.Get();
	}
	if (!Node)
	{
		Node = McpAddScsNode(SCS, UNavModifierComponent::StaticClass(), TEXT("CrowdObstacle"));
	}
	UNavModifierComponent* Template = Node ? Cast<UNavModifierComponent>(Node->ComponentTemplate) : nullptr;
	if (!Template)
	{
		Error = FString::Printf(TEXT("Could not give %s its CrowdObstacle nav modifier."), *Path);
		Was.bChanged = !Was.bMade;
		return nullptr;
	}
	// Nothing of the obstacle collides, so the modifier takes its failsafe box: the agent's capsule, in a Null area.
	const UCapsuleComponent* Capsule = Default->GetCapsuleComponent();
	const FVector Extent = Capsule ? FVector(Capsule->GetScaledCapsuleRadius(), Capsule->GetScaledCapsuleRadius(), Capsule->GetScaledCapsuleHalfHeight()) : FVector(34.0, 34.0, 88.0);
	const UPackage* Package = Obstacle->GetOutermost();
	if (!Was.bHadModifier || !Was.Extent.Equals(Extent) || Was.Area.Get() != UNavArea_Null::StaticClass())
	{
		Was.bChanged = !Was.bMade;
		Template->Modify();
		Template->FailsafeExtent = Extent;
		Template->SetAreaClass(UNavArea_Null::StaticClass());
		FKismetEditorUtilities::CompileBlueprint(Obstacle);
	}
	else if (!Package->IsDirty() && McpSafeOperations::McpPackageHasBackingFile(Package->GetName()))
	{
		return Obstacle; // already this agent's obstacle, and saved as such: nothing to write
	}
	if (!McpSafeAssetSave(Obstacle))
	{
		Error = FString::Printf(TEXT("Could not save %s."), *Path);
		return nullptr;
	}
	return Obstacle;
}

FString PutBackSeatObstacle(FSeatObstacleBefore& Before)
{
	FString Left;
	UBlueprint* Obstacle = Before.Obstacle.Get();
	const FString Path = Obstacle ? Obstacle->GetPathName() : FString();
	if (Obstacle && Before.bMade)
	{
		if (!McpSafeOperations::McpDeleteAssetAndFile(Path))
		{
			Left = FString::Printf(TEXT("%s, the seat obstacle this call made, could not be deleted: delete it."), *Path);
		}
	}
	else if (Obstacle && Before.bChanged)
	{
		USCS_Node* Node = CrowdObstacleNode(Obstacle);
		UNavModifierComponent* Template = Node ? Cast<UNavModifierComponent>(Node->ComponentTemplate) : nullptr;
		if (Template && Before.bHadModifier)
		{
			Template->Modify();
			Template->FailsafeExtent = Before.Extent;
			Template->SetAreaClass(Before.Area.Get());
		}
		else if (Node && !Before.bHadModifier)
		{
			Obstacle->SimpleConstructionScript->RemoveNode(Node);
		}
		FKismetEditorUtilities::CompileBlueprint(Obstacle);
		if (!McpSafeAssetSave(Obstacle))
		{
			Left = FString::Printf(TEXT("%s, the agent's seat obstacle, is as it was in the editor but could not be saved so: save it."), *Path);
		}
	}
	Before = FSeatObstacleBefore();
	return Left;
}

FString CrowdNavmeshCutsObstacles(UWorld* World)
{
	TArray<FString> Modes;
	for (TActorIterator<ANavigationData> It(World); It; ++It)
	{
		if (It->IsA<AAbstractNavData>())
		{
			continue; // no mesh to cut: the navigation system's stand-in for paths without one
		}
		FEnumProperty* Mode = CastField<FEnumProperty>(It->GetClass()->FindPropertyByName(TEXT("RuntimeGeneration")));
		if (!Mode)
		{
			continue;
		}
		void* Address = Mode->ContainerPtrToValuePtr<void>(*It);
		const int64 Now = Mode->GetUnderlyingProperty()->GetSignedIntPropertyValue(Address);
		if (Now == static_cast<int64>(ERuntimeGenerationType::Static))
		{
			It->Modify();
			Mode->GetUnderlyingProperty()->SetIntPropertyValue(Address, static_cast<int64>(ERuntimeGenerationType::DynamicModifiersOnly));
			FPropertyChangedEvent Changed(Mode);
			It->PostEditChangeProperty(Changed);
			Modes.Add(It->GetActorLabel() + TEXT(": Static -> DynamicModifiersOnly"));
			continue;
		}
		Modes.Add(It->GetActorLabel() + TEXT(": ") + Mode->GetEnum()->GetNameStringByValue(Now));
	}
	return FString::Join(Modes, TEXT(", "));
}
} // namespace McpCrowd
