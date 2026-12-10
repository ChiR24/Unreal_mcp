// Copyright (c) 2025 EngineWire Contributors
//
// The assets populate_lanes makes: a Mass StateTree that wanders the lanes (find the next target along the lane or the
// next lane after it, follow the path there, again; stand a moment and retry when no lane leads on) and an entity config
// with the engine traits a lane agent needs. Traits and tasks are found by class path and their protected settings filled
// by reflection: from UE 5.7 most are not exported, and every one is a runtime class, so nothing here is needed in a game.

#include "Agents/McpLaneAgentsAssets.h"

#if MCP_HAS_ZONEGRAPH && MCP_HAS_MASS // the engine plugin this file reads is linked (EngineWireZoneGraph.Build.cs)

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/StaticMesh.h"
#include "MassCommonFragments.h"
#include "MassEntityConfigAsset.h"
#include "MassEntityTraitBase.h"
#include "MassMovementFragments.h"
#include "MassRepresentationTypes.h"
#include "Misc/OutputDeviceRedirector.h"
#include "StateTree.h"
#include "StateTreeCompilerLog.h"
#include "StateTreeEditingSubsystem.h"
#include "StateTreeEditorData.h"
#include "StateTreeNodeBase.h"
#include "StateTreeState.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"

namespace McpLaneAgents
{
namespace
{
template <typename T>
T* StructField(void* Owner, const UStruct* Type, const TCHAR* Name)
{
	const FStructProperty* Property = Owner && Type ? CastField<FStructProperty>(Type->FindPropertyByName(Name)) : nullptr;
	return Property && Property->Struct == T::StaticStruct() ? Property->ContainerPtrToValuePtr<T>(Owner) : nullptr;
}

template <typename T>
T* GetOrCreate(const FString& PackageName, FString& Error)
{
	const FString ObjectPath = PackageName + TEXT(".") + FPackageName::GetLongPackageAssetName(PackageName);
	UObject* Found = FPackageName::DoesPackageExist(PackageName) || FindPackage(nullptr, *PackageName) ? StaticLoadObject(UObject::StaticClass(), nullptr, *ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet) : nullptr;
	if (Found && !Found->IsA<T>())
	{
		Error = FString::Printf(TEXT("%s is a %s, not a %s."), *ObjectPath, *Found->GetClass()->GetName(), *T::StaticClass()->GetName());
		return nullptr;
	}
	T* Asset = Cast<T>(Found);
	if (!Asset)
	{
		FString Code;
		Asset = McpNewObjectInNewPackage<T>(PackageName, FName(*FPackageName::GetLongPackageAssetName(PackageName)), Error, Code);
		if (!Asset)
		{
			return nullptr;
		}
		FAssetRegistryModule::AssetCreated(Asset);
	}
	Asset->Modify();
	return Asset;
}

FStateTreeEditorNode* AddTask(UStateTreeState& State, const TCHAR* Path)
{
	const UScriptStruct* Type = FindObject<UScriptStruct>(nullptr, Path);
	if (!Type)
	{
		return nullptr;
	}
	FStateTreeEditorNode& Node = State.Tasks.AddDefaulted_GetRef();
#if MCP_HAS_STATE_TREE_EDITOR_NODE_INITIALIZE
	Node.InitializeAs(&State, Type);
#else
	// What UStateTreeState::AddTask<T> does on this engine, for a task struct known only at run time.
	Node.ID = FGuid::NewGuid();
	Node.Node.InitializeAs(Type);
	if (const FStateTreeNodeBase* Base = Node.Node.GetPtr<FStateTreeNodeBase>())
	{
		if (const UScriptStruct* InstanceType = Cast<const UScriptStruct>(Base->GetInstanceDataType()))
		{
			Node.Instance.InitializeAs(InstanceType);
		}
		else if (const UClass* InstanceClass = Cast<const UClass>(Base->GetInstanceDataType()))
		{
			Node.InstanceObject = NewObject<UObject>(&State, InstanceClass);
		}
	}
#endif
	return &Node;
}

// The engine's own messages while it builds the config's template (LogMass warnings and errors name a missing fragment).
struct FCapture final : public FOutputDevice
{
	FCriticalSection Lock;
	TArray<FString> Lines;
	virtual bool CanBeUsedOnAnyThread() const override { return true; }
	virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
	virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if ((Verbosity & ELogVerbosity::VerbosityMask) <= ELogVerbosity::Warning && Category.ToString().StartsWith(TEXT("LogMass")))
		{
			FScopeLock Guard(&Lock);
			Lines.AddUnique(Text);
		}
	}
};
} // namespace

UStateTree* MakeTree(const FString& PackageName, TArray<FString>& Errors)
{
	FString Error;
	UStateTree* Tree = GetOrCreate<UStateTree>(PackageName, Error);
	UClass* Schema = FindObject<UClass>(nullptr, TEXT("/Script/MassAIBehavior.MassStateTreeSchema"));
	if (!Tree || !Schema)
	{
		Errors.Add(Tree ? FString(TEXT("The MassAI plugin's StateTree schema is not loaded.")) : Error);
		return nullptr;
	}
	UStateTreeEditorData* Data = NewObject<UStateTreeEditorData>(Tree, NAME_None, RF_Transactional);
	Tree->EditorData = Data;
	Data->Schema = NewObject<UStateTreeSchema>(Data, Schema);
	UStateTreeState& Root = Data->AddSubTree(FName(TEXT("Root")));
	UStateTreeState& Wander = Root.AddChildState(FName(TEXT("Wander")));
	UStateTreeState& Idle = Root.AddChildState(FName(TEXT("Idle")));
	const FStateTreeEditorNode* Find = AddTask(Wander, TEXT("/Script/MassCrowd.MassZoneGraphFindWanderTarget"));
	const FStateTreeEditorNode* Follow = AddTask(Wander, TEXT("/Script/MassAIBehavior.MassZoneGraphPathFollowTask"));
	FStateTreeEditorNode* Stand = AddTask(Idle, TEXT("/Script/MassAIBehavior.MassZoneGraphStandTask"));
	if (!Find || !Follow || !Stand || !Data->AddPropertyBinding(*Find, TEXT("WanderTargetLocation"), *Follow, TEXT("TargetLocation")))
	{
		Errors.Add(TEXT("This engine's MassAI and MassCrowd plugins lack the ZoneGraph wander, path follow or stand tasks."));
		return nullptr;
	}
	if (const FFloatProperty* Duration = CastField<FFloatProperty>(Stand->Instance.GetScriptStruct()->FindPropertyByName(TEXT("Duration"))))
	{
		Duration->SetPropertyValue_InContainer(Stand->Instance.GetMutableMemory(), 1.5f);
	}
	Wander.AddTransition(EStateTreeTransitionTrigger::OnStateSucceeded, EStateTreeTransitionType::GotoState, &Wander);
	Wander.AddTransition(EStateTreeTransitionTrigger::OnStateFailed, EStateTreeTransitionType::GotoState, &Idle);
	Idle.AddTransition(EStateTreeTransitionTrigger::OnStateCompleted, EStateTreeTransitionType::GotoState, &Wander);
	FStateTreeCompilerLog Log;
	const bool bCompiled = UStateTreeEditingSubsystem::CompileStateTree(Tree, Log);
#if MCP_HAS_STATE_TREE_COMPILER_LOG_TOKENIZED
	for (const TSharedRef<FTokenizedMessage>& Message : Log.ToTokenizedMessages())
	{
		if (Message->GetSeverity() == EMessageSeverity::Error)
		{
			Errors.Add(Message->ToText().ToString());
		}
	}
#else
	// The log keeps its messages in a protected property here: read through reflection.
	if (const FArrayProperty* Messages = FindFProperty<FArrayProperty>(FStateTreeCompilerLog::StaticStruct(), TEXT("Messages")))
	{
		FScriptArrayHelper Rows(Messages, Messages->ContainerPtrToValuePtr<void>(&Log));
		for (int32 Index = 0; Index < Rows.Num(); ++Index)
		{
			const FStateTreeCompilerLogMessage& Row = *reinterpret_cast<const FStateTreeCompilerLogMessage*>(Rows.GetRawPtr(Index));
			if (Row.Severity == EMessageSeverity::Error)
			{
				Errors.Add(Row.Message);
			}
		}
	}
#endif
	if (!bCompiled && Errors.IsEmpty())
	{
		Errors.Add(TEXT("The StateTree did not compile."));
	}
	return bCompiled ? Tree : nullptr;
}

UMassEntityConfigAsset* MakeConfig(const FString& PackageName, UStateTree* Tree, const FProfile& Profile, TArray<FString>& Errors)
{
	FString Error;
	UMassEntityConfigAsset* Asset = GetOrCreate<UMassEntityConfigAsset>(PackageName, Error);
	if (!Asset)
	{
		Errors.Add(Error);
		return nullptr;
	}
	FMassEntityConfig& Config = Asset->GetMutableConfig();
	// A rerun's traits are made anew: the ones it had leave the package (else each run orphans a set in it, and a stale
	// visualization trait goes on being saved with its old mesh). The move is recorded in the open undo step, as the
	// editor's own replacement of an instanced object is, so undoing it (a refused rerun's, or the user's) puts them back
	// in the package along with the config's list of them.
	TArray<UObject*> Old;
	GetObjectsWithOuter(Asset, Old);
	for (UObject* Each : Old)
	{
		if (Each->IsA<UMassEntityTraitBase>())
		{
			Each->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
		}
	}
	if (const FArrayProperty* Traits = CastField<FArrayProperty>(FMassEntityConfig::StaticStruct()->FindPropertyByName(TEXT("Traits"))))
	{
		FScriptArrayHelper(Traits, Traits->ContainerPtrToValuePtr<void>(&Config)).EmptyValues();
	}
	const TCHAR* Classes[] = {
		TEXT("/Script/MassSpawner.MassAssortedFragmentsTrait"), TEXT("/Script/MassCrowd.MassCrowdMemberTrait"),
		TEXT("/Script/MassMovement.MassMovementTrait"), TEXT("/Script/MassNavigation.MassSteeringTrait"),
		TEXT("/Script/MassNavigation.MassSmoothOrientationTrait"), TEXT("/Script/MassNavigation.MassObstacleAvoidanceTrait"),
		TEXT("/Script/MassNavigation.MassNavigationObstacleTrait"), TEXT("/Script/MassZoneGraphNavigation.MassZoneGraphNavigationTrait"),
		TEXT("/Script/MassAIBehavior.MassStateTreeTrait"), TEXT("/Script/MassLOD.MassLODCollectorTrait"),
		TEXT("/Script/MassCrowd.MassCrowdVisualizationTrait")};
	for (const TCHAR* Path : Classes)
	{
		UClass* Class = FindObject<UClass>(nullptr, Path);
		// Made and set up before it joins the config: the visualization trait logs an error for a missing mesh whenever
		// it is serialized without one, and an object made transactional inside a transaction is written to the undo
		// buffer as it is made. So it becomes transactional, and is recorded as made, once its mesh is set.
		UMassEntityTraitBase* Trait = Class && Class->IsChildOf<UMassEntityTraitBase>() ? NewObject<UMassEntityTraitBase>(Asset, Class) : nullptr;
		if (!Trait)
		{
			Errors.Add(FString::Printf(TEXT("This engine has no Mass trait %s."), Path));
			continue;
		}
		const FArrayProperty* List = CastField<FArrayProperty>(Class->FindPropertyByName(TEXT("Fragments")));
		const FStructProperty* Item = List ? CastField<FStructProperty>(List->Inner) : nullptr;
		if (TArray<FInstancedStruct>* Fragments = Item && Item->Struct == FInstancedStruct::StaticStruct() ? List->ContainerPtrToValuePtr<TArray<FInstancedStruct>>(Trait) : nullptr)
		{
			FAgentRadiusFragment Radius;
			Radius.Radius = static_cast<float>(Profile.RadiusCm);
			Fragments->Reset();
			Fragments->Add(FInstancedStruct::Make(FTransformFragment()));
			Fragments->Add(FInstancedStruct::Make(Radius));
			// The actor slot the visualization needs (a high detail actor, when one is set, takes it near the viewer).
			if (const UScriptStruct* ActorSlot = FindObject<UScriptStruct>(nullptr, TEXT("/Script/MassActors.MassActorFragment")))
			{
				Fragments->AddDefaulted_GetRef().InitializeAs(ActorSlot);
			}
		}
		if (FMassMovementParameters* Movement = StructField<FMassMovementParameters>(Trait, Class, TEXT("Movement")))
		{
			Movement->DefaultDesiredSpeed = static_cast<float>(Profile.SpeedCmS);
			Movement->DefaultDesiredSpeedVariance = static_cast<float>(Profile.SpeedVariance);
			Movement->MaxSpeed = static_cast<float>(Profile.SpeedCmS * 1.5);
			Movement->MaxAcceleration = static_cast<float>(FMath::Max(250.0, Profile.SpeedCmS));
		}
		if (const FObjectProperty* State = CastField<FObjectProperty>(Class->FindPropertyByName(TEXT("StateTree"))))
		{
			State->SetObjectPropertyValue_InContainer(Trait, Tree);
		}
		if (FStaticMeshInstanceVisualizationDesc* Visual = StructField<FStaticMeshInstanceVisualizationDesc>(Trait, Class, TEXT("StaticMeshInstanceDesc")))
		{
			Visual->Meshes.Reset();
			FMassStaticMeshInstanceVisualizationMeshDesc& Mesh = Visual->Meshes.AddDefaulted_GetRef();
			Mesh.Mesh = LoadObject<UStaticMesh>(nullptr, *Profile.Mesh);
			const FTransform Placed(FRotator::ZeroRotator, FVector(0.0, 0.0, (Mesh.Mesh ? -Mesh.Mesh->GetBoundingBox().Min.Z : 50.0) * Profile.MeshScale.Z), Profile.MeshScale);  // its bottom on the ground
#if MCP_HAS_MASS_MESH_DESC_LOCAL_TRANSFORM
			Mesh.LocalTransform = Placed;
#else
			Visual->bUseTransformOffset = true; // one mesh, so the visualization's own offset places it
			Visual->TransformOffset = Placed;
#endif
			if (!Mesh.Mesh)
			{
				Errors.Add(FString::Printf(TEXT("No static mesh at %s."), *Profile.Mesh));
			}
		}
		Trait->SetFlags(RF_Transactional);
		if (GUndo)
		{
			Trait->MarkAsGarbage();  // as NewObject records a new object: an undo marks it gone
			SaveToTransactionBuffer(Trait, false);
			Trait->ClearGarbage();
		}
		Config.AddTrait(*Trait);
	}
	return Errors.IsEmpty() ? Asset : nullptr;
}

bool Validate(UMassEntityConfigAsset& Config, const UWorld& World, TArray<FString>& Messages)
{
	FCapture Capture;
	GLog->AddOutputDevice(&Capture);
	const bool bValid = Config.GetMutableConfig().ValidateEntityTemplate(World);
	GLog->Flush();
	GLog->RemoveOutputDevice(&Capture);
	FScopeLock Guard(&Capture.Lock);
	Messages = Capture.Lines;
	return bValid && Messages.IsEmpty();
}
} // namespace McpLaneAgents

#endif // MCP_HAS_ZONEGRAPH && MCP_HAS_MASS
