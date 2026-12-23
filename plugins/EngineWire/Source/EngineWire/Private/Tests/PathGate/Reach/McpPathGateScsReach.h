#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Requests/McpUndoLedger.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Security/McpWriteBarrier.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Tests/PathGate/McpPathGateFixture.h"

// What the tests of a held caller's component edits share: a Blueprint of Team A's, a level of each team's with a copy of
// it, and manage_blueprint's calls watched by the write barrier.
namespace McpPathGateScsReach
{
// A Blueprint of Team A's made from Parent (AActor when none), with a SceneComponent node for each of Parts and an Extra
// node when given, compiled.
inline UBlueprint* MakeBlueprint(FMcpPathGateFixture& Fixture, const FString& Name, const TArray<const TCHAR*>& Parts, UClass* Extra = nullptr,
	UClass* Parent = nullptr)
{
	UPackage* Package = McpCreatePackageOrNull(Fixture.TeamA + TEXT("/") + Name);
	if (!Package)
	{
		return nullptr;
	}
	Fixture.Packages.Add(Package);
	UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(Parent ? Parent : AActor::StaticClass(), Package, *Name, BPTYPE_Normal,
		UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	if (!Blueprint || !Blueprint->SimpleConstructionScript)
	{
		return nullptr;
	}
	Fixture.Keep(Blueprint);
	for (const TCHAR* Part : Parts)
	{
		Blueprint->SimpleConstructionScript->AddNode(Blueprint->SimpleConstructionScript->CreateNode(USceneComponent::StaticClass(), Part));
	}
	if (Extra)
	{
		Blueprint->SimpleConstructionScript->AddNode(Blueprint->SimpleConstructionScript->CreateNode(Extra, TEXT("Extra")));
	}
	FKismetEditorUtilities::CompileBlueprint(Blueprint);
	return Blueprint->GeneratedClass ? Blueprint : nullptr;
}

// A level of Folder's team: a world of its own in a package there that is never saved.
inline UWorld* MakeLevel(FMcpPathGateFixture& Fixture, const FString& Folder, const TCHAR* Name)
{
	UPackage* Package = McpCreatePackageOrNull(Folder + TEXT("/") + Name);
	if (!Package)
	{
		return nullptr;
	}
	Fixture.Packages.Add(Package);
	return UWorld::CreateWorld(EWorldType::Editor, false, FName(Name), Package, true);
}

// A copy of Class placed in World as a level's own actor is (not transient), so a write to it marks its level changed.
inline void Place(UWorld& World, UClass* Class, const TCHAR* Name)
{
	FActorSpawnParameters Params;
	Params.Name = MakeUniqueObjectName(World.PersistentLevel, Class, Name);
	World.SpawnActor<AActor>(Class, FTransform::Identity, Params);
}

// World's copy of Class, found again after each compile re-creates it.
inline AActor* CopyIn(const UWorld* World, const UClass* Class)
{
	for (AActor* Actor : World->PersistentLevel->Actors)
	{
		if (IsValid(Actor) && Actor->GetClass() == Class)
		{
			return Actor;
		}
	}
	return nullptr;
}

// Actor's component Name, of class T.
template <typename T>
T* PartOf(const AActor* Actor, const TCHAR* Name)
{
	if (!Actor)
	{
		return nullptr;
	}
	TInlineComponentArray<T*> Parts(Actor);
	T* const* Found = Parts.FindByPredicate([Name](const T* Each) { return Each && Each->GetFName() == Name; });
	return Found ? *Found : nullptr;
}

// manage_blueprint's Body as Caller in a request bracket as a dispatch opens one, the write barrier watching it, and its
// reply as the funnel sends it: a change outside the caller's paths turns it into the barrier's refusal.
inline FMcpCapturedResponse RunWatched(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal& Caller, const TSharedPtr<FJsonObject>& Body)
{
	static int32 Count = 0;
	const FString Id = FString::Printf(TEXT("path-gate-scs-reach-%d"), ++Count);
	FMcpResponseCaptureRegistry::Get().Begin(Id, false);
	McpPrequeueGate::RememberRequestPrincipal(Id, Caller);
	McpUndoLedger::Begin(Id);
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Caller);
		const McpWriteBarrier::FScope Barrier(Id);
		Bridge.RunHandlerInProcess(Id, TEXT("manage_blueprint"), Body, nullptr);
	}
	McpUndoLedger::Flush();
	McpWriteBarrier::SettleBracket(Id);
	McpUndoLedger::End();
	McpPrequeueGate::ForgetRequestPrincipal(Id);
	return FMcpResponseCaptureRegistry::Get().End(Id);
}

inline TSharedPtr<FJsonObject> Call(const TCHAR* Action, const FString& Blueprint, const TCHAR* Component)
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("action"), Action);
	Body->SetStringField(TEXT("blueprintPath"), Blueprint);
	Body->SetStringField(TEXT("componentName"), Component);
	Body->SetBoolField(TEXT("save"), false);
	return Body;
}

inline TSharedPtr<FJsonObject> Batch(const FString& Blueprint, const TArray<TSharedPtr<FJsonObject>>& Ops)
{
	TArray<TSharedPtr<FJsonValue>> Values;
	for (const TSharedPtr<FJsonObject>& Each : Ops)
	{
		Values.Add(MakeShared<FJsonValueObject>(Each));
	}
	const TSharedPtr<FJsonObject> Body = Call(TEXT("modify_scs"), Blueprint, TEXT(""));
	Body->SetArrayField(TEXT("operations"), Values);
	return Body;
}

inline TSharedPtr<FJsonObject> Op(const TCHAR* Type, const TCHAR* Component)
{
	const TSharedPtr<FJsonObject> Each = MakeShared<FJsonObject>();
	Each->SetStringField(TEXT("type"), Type);
	Each->SetStringField(TEXT("componentName"), Component);
	return Each;
}

inline TSharedPtr<FJsonObject> Fields(const TCHAR* First, double FirstValue, const TCHAR* Second, double SecondValue, const TCHAR* Third,
	double ThirdValue)
{
	const TSharedPtr<FJsonObject> Each = MakeShared<FJsonObject>();
	Each->SetNumberField(First, FirstValue);
	Each->SetNumberField(Second, SecondValue);
	Each->SetNumberField(Third, ThirdValue);
	return Each;
}
} // namespace McpPathGateScsReach
#endif
