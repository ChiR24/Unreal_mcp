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
#include "Engine/Blueprint.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SCS_Node.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Blueprints/McpScsLookup.h"
#include "GameFramework/Character.h"
#include "Common/McpActorStore.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "NavAreas/NavArea_Null.h"
#include "Safety/McpSafeOperations.h"
#include "NavModifierComponent.h"
#include "NavigationData.h"
#include "AbstractNavData.h"

namespace McpCrowd
{
FString SeatObstaclePath(const FString& AgentPath)
{
	return FPackageName::ObjectPathToPackageName(AgentPath) + TEXT("_Obstacle");
}

UBlueprint* SeatObstacleBlueprint(const UBlueprint* Agent, FString& Error)
{
	const ACharacter* Default = Agent && Agent->GeneratedClass ? Cast<ACharacter>(Agent->GeneratedClass->GetDefaultObject()) : nullptr;
	const FString Path = Default ? SeatObstaclePath(Agent->GetPathName()) : FString();
	UBlueprint* Obstacle = Default ? McpActorStore::ActorBlueprint(Path, TEXT("a seated agent's nav obstacle"), Error) : nullptr;
	USimpleConstructionScript* SCS = Obstacle ? Obstacle->SimpleConstructionScript : nullptr;
	if (!SCS)
	{
		Error = Default ? Error : FString(TEXT("The agent Blueprint is no Character."));
		return nullptr;
	}
	USCS_Node* Node = FindScsNodeByName(SCS, TEXT("CrowdObstacle"));
	if (!Node)
	{
		Node = McpAddScsNode(SCS, UNavModifierComponent::StaticClass(), TEXT("CrowdObstacle"));
	}
	UNavModifierComponent* Template = Node ? Cast<UNavModifierComponent>(Node->ComponentTemplate) : nullptr;
	if (!Template)
	{
		Error = FString::Printf(TEXT("Could not give %s its CrowdObstacle nav modifier."), *Path);
		return nullptr;
	}
	// Nothing of the obstacle collides, so the modifier takes its failsafe box: the agent's capsule, in a Null area.
	const UCapsuleComponent* Capsule = Default->GetCapsuleComponent();
	Template->Modify();
	Template->FailsafeExtent = Capsule ? FVector(Capsule->GetScaledCapsuleRadius(), Capsule->GetScaledCapsuleRadius(), Capsule->GetScaledCapsuleHalfHeight()) : FVector(34.0, 34.0, 88.0);
	Template->SetAreaClass(UNavArea_Null::StaticClass());
	FKismetEditorUtilities::CompileBlueprint(Obstacle);
	if (!McpSafeAssetSave(Obstacle))
	{
		Error = FString::Printf(TEXT("Could not save %s."), *Path);
		return nullptr;
	}
	return Obstacle;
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
