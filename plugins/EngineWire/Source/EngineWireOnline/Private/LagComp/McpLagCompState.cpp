// Copyright (c) 2025 EngineWire Contributors
//
// Lag compensation as the engine and the project hold it: UPhysicsSettings's prediction and async physics settings
// (read by reflection, as their layout differs between engine versions), the replicated physics actors of the editor
// level and of Blueprints with their physics replication mode, the characters' movement authority flags, the
// GameNetworkManager defaults, and the physics history a running game world keeps.

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "LagComp/McpLagComp.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Engine.h"
#include "Engine/NetDriver.h"
#include "Engine/PackageMapClient.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "EngineUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameNetworkManager.h"
#include "HAL/IConsoleManager.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "UObject/UnrealType.h"

#if MCP_HAS_CHAOS_REWIND_CAPACITY
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "RewindData.h"
#endif

namespace McpLagComp
{
namespace
{
const TPair<const TCHAR*, int32> ModeNames[] = {{TEXT("default"), 0}, {TEXT("predictive_interpolation"), 1}, {TEXT("resimulation"), 2}, {TEXT("none"), 255}};

bool LagBool(const UStruct* Struct, const void* Container, const TCHAR* Name, bool& Out)
{
	const FBoolProperty* Property = Struct ? FindFProperty<FBoolProperty>(Struct, Name) : nullptr;
	if (Property)
	{
		Out = Property->GetPropertyValue_InContainer(Container);
	}
	return Property != nullptr;
}

bool LagNumber(const UStruct* Struct, const void* Container, const TCHAR* Name, double& Out)
{
	const FNumericProperty* Property = Struct ? FindFProperty<FNumericProperty>(Struct, Name) : nullptr;
	if (Property)
	{
		const void* Value = Property->ContainerPtrToValuePtr<void>(Container);
		Out = Property->IsFloatingPoint() ? Property->GetFloatingPointPropertyValue(Value) : static_cast<double>(Property->GetSignedIntPropertyValue(Value));
	}
	return Property != nullptr;
}

// The body that moves the actor: its root primitive, or the root of the Blueprint's added components.
const UPrimitiveComponent* RootBody(const AActor& Actor)
{
	if (const UPrimitiveComponent* Root = Cast<UPrimitiveComponent>(Actor.GetRootComponent()))
	{
		return Root;
	}
	for (const UBlueprintGeneratedClass* Class = Cast<UBlueprintGeneratedClass>(Actor.GetClass()); Class; Class = Cast<UBlueprintGeneratedClass>(Class->GetSuperClass()))
	{
		for (const USCS_Node* Node : Class->SimpleConstructionScript ? Class->SimpleConstructionScript->GetRootNodes() : TArray<USCS_Node*>())
		{
			if (const UPrimitiveComponent* Body = Node ? Cast<UPrimitiveComponent>(Node->ComponentTemplate) : nullptr)
			{
				return Body;
			}
		}
	}
	return nullptr;
}

void ReadActor(const AActor& Actor, const FString& Name, FFacts& Out)
{
	const UPrimitiveComponent* Body = RootBody(Actor);
	if (Actor.GetIsReplicated() && Actor.IsReplicatingMovement() && Body && Body->BodyInstance.bSimulatePhysics)
	{
		Out.PhysicsActors.Add({Name, ModeName(GetMode(Actor)), Actor.IsA<APawn>()});
	}
	const ACharacter* Character = Cast<ACharacter>(&Actor);
	const UCharacterMovementComponent* Movement = Character ? Character->GetCharacterMovement() : nullptr;
	if (!Movement)
	{
		return;
	}
	++Out.Characters;
	for (const TCHAR* Flag : {TEXT("bServerAcceptClientAuthoritativePosition"), TEXT("bIgnoreClientMovementErrorChecksAndCorrection")})
	{
		bool bOn = false;
		if (LagBool(Movement->GetClass(), Movement, Flag, bOn) && bOn)
		{
			Out.ClientAuthority.Add(FString::Printf(TEXT("%s (%s)"), *Name, Flag));
		}
	}
}
} // namespace

// The mode property and the number inside it (an enum property's underlying value, at the enum's own address).
const FProperty* ModeField(const FNumericProperty*& Number)
{
	const FProperty* Property = FindFProperty<FProperty>(AActor::StaticClass(), TEXT("PhysicsReplicationMode"));
	const FEnumProperty* AsEnum = CastField<FEnumProperty>(Property);
	Number = AsEnum ? AsEnum->GetUnderlyingProperty() : CastField<FNumericProperty>(Property);
	return Number ? Property : nullptr;
}

bool ModeAvailable()
{
	const FNumericProperty* Number = nullptr;
	return ModeField(Number) != nullptr;
}

int64 GetMode(const AActor& Actor)
{
	const FNumericProperty* Number = nullptr;
	const FProperty* Property = ModeField(Number);
	return Property ? Number->GetSignedIntPropertyValue(Property->ContainerPtrToValuePtr<void>(static_cast<const void*>(&Actor))) : 0;
}

void SetMode(AActor& Actor, int64 Value)
{
	const FNumericProperty* Number = nullptr;
	if (const FProperty* Property = ModeField(Number))
	{
		Number->SetIntPropertyValue(Property->ContainerPtrToValuePtr<void>(static_cast<void*>(&Actor)), Value);
	}
}

FString ModeName(int64 Value)
{
	for (const TPair<const TCHAR*, int32>& Each : ModeNames)
	{
		if (Each.Value == Value)
		{
			return Each.Key;
		}
	}
	return FString::Printf(TEXT("%lld"), Value);
}

int32 ModeValue(const FString& Name)
{
	for (const TPair<const TCHAR*, int32>& Each : ModeNames)
	{
		if (Name == Each.Key)
		{
			return Each.Value;
		}
	}
	return -1;
}

void ForEachInScope(const TArray<FString>& Paths, const TArray<FString>& ClassPaths, TFunctionRef<void(AActor&, const FString&, UBlueprint*)> Visit)
{
	// A level withheld from the caller has no actors in scope; its Blueprints under Paths still are.
	if (UWorld* World = McpHandlerUtils::GetEditorWorld())
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			Visit(**It, It->GetActorLabel(), nullptr);
		}
	}
	TArray<FAssetData> Assets;
	if (!Paths.IsEmpty())
	{
		FARFilter Filter;
		MCP_AR_FILTER_ADD_CLASS(Filter, UBlueprint::StaticClass());
		Filter.bRecursivePaths = Filter.bRecursiveClasses = true;
		for (const FString& Path : Paths)
		{
			Filter.PackagePaths.Add(FName(*Path));
		}
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().GetAssets(Filter, Assets);
	}
	TArray<TPair<UClass*, UBlueprint*>> Classes;
	const auto Add = [&Classes](UClass* Class, UBlueprint* Owner)
	{
		if (Class && Class->IsChildOf<AActor>() && !Classes.ContainsByPredicate([Class](const TPair<UClass*, UBlueprint*>& Each) { return Each.Key == Class; }))
		{
			Classes.Add({Class, Owner});
		}
	};
	for (const FAssetData& Asset : Assets)
	{
		UBlueprint* Blueprint = Cast<UBlueprint>(Asset.GetAsset());
		Add(Blueprint ? Blueprint->GeneratedClass.Get() : nullptr, Blueprint);
	}
	for (const FString& Path : ClassPaths)
	{
		UClass* Class = LoadObject<UClass>(nullptr, *Path);
		UBlueprint* Blueprint = Class ? UBlueprint::GetBlueprintFromClass(Class) : LoadObject<UBlueprint>(nullptr, *Path);
		Add(Class ? Class : Blueprint ? Blueprint->GeneratedClass.Get() : nullptr, Blueprint);
	}
	for (const TPair<UClass*, UBlueprint*>& Each : Classes)
	{
		Visit(*CastChecked<AActor>(Each.Key->GetDefaultObject()), Each.Key->GetName(), Each.Value);
	}
}

FFacts ReadFacts(const TArray<FString>& Paths, const TArray<FString>& ClassPaths, double TargetLatencyMs)
{
	FFacts Out;
	Out.TargetLatencyMs = TargetLatencyMs;
	const UPhysicsSettings* Settings = GetDefault<UPhysicsSettings>();
	const FStructProperty* Prediction = FindFProperty<FStructProperty>(UPhysicsSettings::StaticClass(), TEXT("PhysicsPrediction"));
	const void* PredictionValue = Prediction ? Prediction->ContainerPtrToValuePtr<void>(Settings) : nullptr;
	Out.bPredictionAvailable = Prediction && LagBool(Prediction->Struct, PredictionValue, TEXT("bEnablePhysicsPrediction"), Out.bPrediction);
	if (Prediction)
	{
		LagBool(Prediction->Struct, PredictionValue, TEXT("bEnablePhysicsHistoryCapture"), Out.bHistoryCapture);
		LagNumber(Prediction->Struct, PredictionValue, TEXT("MaxSupportedLatencyPrediction"), Out.MaxLatencyMs);
	}
	LagBool(UPhysicsSettings::StaticClass(), Settings, TEXT("bTickPhysicsAsync"), Out.bAsync);
	double Step = 0.0;
	LagNumber(UPhysicsSettings::StaticClass(), Settings, TEXT("AsyncFixedTimeStepSize"), Step);
	Out.StepMs = Step * 1000.0;
	Out.bModeAvailable = ModeAvailable();
	// What the owning client sends the server and how far it leads, as the engine scales both (McpLagCompDeliveryFacts.cpp).
	Out.bDeliveryKnown = ReadDelivery(Out.StepMs, Out.Delivery);

	const AGameNetworkManager* Network = GetDefault<AGameNetworkManager>();
	Out.bGnmClientAuthoritative = Network->ClientAuthorativePosition;
	Out.bGnmTimeDiscrepancy = Network->bMovementTimeDiscrepancyDetection;

	ForEachInScope(Paths, ClassPaths, [&Out](AActor& Actor, const FString& Name, UBlueprint*)
	{
		ReadActor(Actor, Name, Out);
		FDelivery Own;
		if (Out.bDeliveryKnown && ReadActorDelivery(Actor, Name, Out.Delivery, Out.StepMs, Own))
		{
			Out.ActorDeliveries.Add(MoveTemp(Own));
		}
	});

#if MCP_HAS_CHAOS_REWIND_CAPACITY
	Out.bRewindCheck = true;
	for (const FWorldContext* ContextHeld : McpHandlerUtils::GetEngineWorldContexts())
	{
		const FWorldContext& Context = *ContextHeld;
		const UWorld* Game = Context.WorldType == EWorldType::PIE || Context.WorldType == EWorldType::Game ? Context.World() : nullptr;
		FPhysScene* Scene = Game ? Game->GetPhysicsScene() : nullptr;
		Chaos::FPhysicsSolver* Solver = Scene ? Scene->GetSolver() : nullptr;
		if (Solver)
		{
			Out.bGameWorld = true;
			const Chaos::FRewindData* Rewind = Solver->GetRewindData();
			Out.bRewindRunning |= Rewind != nullptr;
			// The buffer holds the current frame beside the history it can rewind.
			Out.RewindFrames = Rewind ? FMath::Max(Out.RewindFrames, Rewind->Capacity() - 1) : Out.RewindFrames;
		}
	}
#endif
	return Out;
}

UWorld* ServerWorld()
{
	for (const FWorldContext* ContextHeld : McpHandlerUtils::GetEngineWorldContexts())
	{
		const FWorldContext& Context = *ContextHeld;
		UWorld* World = Context.World();
		if (Context.WorldType == EWorldType::PIE && World && (World->GetNetMode() == NM_ListenServer || World->GetNetMode() == NM_DedicatedServer))
		{
			return World;
		}
	}
	return nullptr;
}

AActor* ClientCopy(UWorld& Server, UWorld& Client, AActor& Actor)
{
	const UNetDriver* From = Server.GetNetDriver();
	const UNetDriver* To = Client.GetNetDriver();
	const FNetworkGUID Guid = From && From->GuidCache ? From->GuidCache->GetNetGUID(&Actor) : FNetworkGUID();
	if (AActor* Copy = Guid.IsValid() && To && To->GuidCache ? Cast<AActor>(To->GuidCache->GetObjectFromNetGUID(Guid, false)) : nullptr)
	{
		return Copy;
	}
	// A level's own actors keep their names in every world.
	for (TActorIterator<AActor> It(&Client); It; ++It)
	{
		if (It->GetFName() == Actor.GetFName() && It->GetClass() == Actor.GetClass())
		{
			return *It;
		}
	}
	return nullptr;
}
} // namespace McpLagComp
