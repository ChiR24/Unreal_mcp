#include "Foundation/BridgeHelpers/Blueprints/McpPropCdoComponents.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Requests/McpUndoLedger.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Security/McpWriteBarrier.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateScsReachTest, "EngineWire.PathGate.ScsReach",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateScsReach
{
// A Blueprint of Team A's made from AActor, with a SceneComponent node for each of Parts and an Extra node when given,
// compiled.
UBlueprint* MakeBlueprint(FMcpPathGateFixture& Fixture, const FString& Name, const TArray<const TCHAR*>& Parts, UClass* Extra = nullptr)
{
	UPackage* Package = McpCreatePackageOrNull(Fixture.TeamA + TEXT("/") + Name);
	if (!Package)
	{
		return nullptr;
	}
	Fixture.Packages.Add(Package);
	UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, *Name, BPTYPE_Normal,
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
UWorld* MakeLevel(FMcpPathGateFixture& Fixture, const FString& Folder, const TCHAR* Name)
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
void Place(UWorld& World, UClass* Class, const TCHAR* Name)
{
	FActorSpawnParameters Params;
	Params.Name = MakeUniqueObjectName(World.PersistentLevel, Class, Name);
	World.SpawnActor<AActor>(Class, FTransform::Identity, Params);
}

// World's copy of Class, found again after each compile re-creates it.
AActor* CopyIn(const UWorld* World, const UClass* Class)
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
FMcpCapturedResponse RunWatched(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal& Caller, const TSharedPtr<FJsonObject>& Body)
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

TSharedPtr<FJsonObject> Call(const TCHAR* Action, const FString& Blueprint, const TCHAR* Component)
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("action"), Action);
	Body->SetStringField(TEXT("blueprintPath"), Blueprint);
	Body->SetStringField(TEXT("componentName"), Component);
	Body->SetBoolField(TEXT("save"), false);
	return Body;
}

TSharedPtr<FJsonObject> Batch(const FString& Blueprint, const TSharedPtr<FJsonObject>& Op)
{
	const TSharedPtr<FJsonObject> Body = Call(TEXT("modify_scs"), Blueprint, TEXT(""));
	Body->SetArrayField(TEXT("operations"), {MakeShared<FJsonValueObject>(Op)});
	return Body;
}

TSharedPtr<FJsonObject> Op(const TCHAR* Type, const TCHAR* Component)
{
	const TSharedPtr<FJsonObject> Each = MakeShared<FJsonObject>();
	Each->SetStringField(TEXT("type"), Type);
	Each->SetStringField(TEXT("componentName"), Component);
	return Each;
}

TSharedPtr<FJsonObject> Fields(const TCHAR* First, double FirstValue, const TCHAR* Second, double SecondValue, const TCHAR* Third,
	double ThirdValue)
{
	const TSharedPtr<FJsonObject> Each = MakeShared<FJsonObject>();
	Each->SetNumberField(First, FirstValue);
	Each->SetNumberField(Second, SecondValue);
	Each->SetNumberField(Third, ThirdValue);
	return Each;
}
} // namespace McpPathGateScsReach

// A held caller's component edits are refused only for a placed copy outside its paths that would take what the call
// writes, and both ways of adding a component agree on what that is. A mesh of its own set as a component is added
// (modify_scs and add_scs_component alike) goes on the template before the compile, so another team's copy takes it as
// its class is rebuilt and the call goes through; a placement on a new component is refused on the batch route as on
// add_scs_component (FollowedDefaults). An edit of a part another team's copy no longer follows (moved by hand) goes
// through and leaves that copy where it is; one it follows is refused before anything changes. Attaching, reparenting and
// removing change only the class, with nothing written to another team's copy outside the compile, and so does the
// overlap setting each of them gives the caller's own copies of a Blueprint that floats.
bool FMcpPathGateScsReachTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateScsReach;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("the editor subsystem"), Bridge))
	{
		return false;
	}
	FMcpPathGateFixture Fixture;
	UBlueprint* Blueprint = MakeBlueprint(Fixture, TEXT("BP_ScsReach") + Fixture.Root.Right(8), {TEXT("Part"), TEXT("Spare"), TEXT("Mount")});
	UWorld* Ours = MakeLevel(Fixture, Fixture.TeamA, TEXT("L_ScsReachOurs"));
	UWorld* Theirs = MakeLevel(Fixture, Fixture.TeamB, TEXT("L_ScsReachTheirs"));
	const auto Done = [Ours, Theirs]()
	{
		for (UWorld* World : {Ours, Theirs})
		{
			if (World) { World->DestroyWorld(false); }
		}
	};
	if (!TestTrue(TEXT("a Blueprint of Team A's and a level of each team's"), Blueprint && Ours && Theirs))
	{
		Done();
		return false;
	}
	UClass* const Class = Blueprint->GeneratedClass;
	Place(*Ours, Class, TEXT("ScsReachOwn"));
	Place(*Theirs, Class, TEXT("ScsReachOther"));
	const FString Path = FMcpPathGateFixture::PathOf(Blueprint);
	const auto NamesTheirs = [](const FMcpCapturedResponse& Reply)
	{
		return Reply.Message.Contains(TEXT("TeamB")) || Reply.Message.Contains(TEXT("L_ScsReach"));
	};
	const auto WentThrough = [this, &NamesTheirs](const TCHAR* What, const FMcpCapturedResponse& Reply)
	{
		TestTrue(FString(What) + TEXT(" answers"), Reply.bCaptured);
		TestTrue(FString::Printf(TEXT("%s goes through for Team A, nothing of Team B's written (%s)"), What, *Reply.Message), Reply.bSuccess);
		TestFalse(FString(What) + TEXT(" names nothing of Team B's"), NamesTheirs(Reply));
	};
	const auto Refused = [this, &NamesTheirs](const TCHAR* What, const FMcpCapturedResponse& Reply)
	{
		TestEqual(FString(What) + TEXT(" is refused"), Reply.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
		TestFalse(FString(What) + TEXT(" before anything changed, not taken back after"), Reply.Message.StartsWith(TEXT("This call changed")));
		TestFalse(FString(What) + TEXT(" naming nothing of Team B's"), NamesTheirs(Reply));
	};

	// A mesh given as a component is added: on the template before the compile, by both routes. The mesh is Team A's own,
	// since a caller held to paths names content by its full path only inside them (the engine's own is refused by that
	// name before anything runs, on every route).
	const UStaticMesh* Mesh = Fixture.Make<UStaticMesh>(Fixture.TeamA, TEXT("SM_ScsReachBody"));
	const FString MeshPath = Mesh->GetPathName();
	const TSharedPtr<FJsonObject> Body = Op(TEXT("add_component"), TEXT("Body"));
	Body->SetStringField(TEXT("componentClass"), TEXT("StaticMeshComponent"));
	Body->SetStringField(TEXT("meshPath"), MeshPath);
	WentThrough(TEXT("modify_scs adding a component with a mesh"), RunWatched(*Bridge, Fixture.A, Batch(Path, Body)));
	const UStaticMeshComponent* TheirBody = PartOf<UStaticMeshComponent>(CopyIn(Theirs, Class), TEXT("Body"));
	const UStaticMesh* TheirMesh = TheirBody ? TheirBody->GetStaticMesh() : nullptr;
	TestTrue(TEXT("Team B's copy has the new component and its mesh, from its rebuilt class"), TheirMesh == Mesh);
	const TSharedPtr<FJsonObject> Shell = Call(TEXT("add_scs_component"), Path, TEXT("Shell"));
	Shell->SetStringField(TEXT("componentClass"), TEXT("StaticMeshComponent"));
	Shell->SetStringField(TEXT("meshPath"), MeshPath);
	Shell->SetObjectField(TEXT("properties"), MakeShared<FJsonObject>());
	WentThrough(TEXT("add_scs_component with a mesh and an empty properties object"), RunWatched(*Bridge, Fixture.A, Shell));

	// A placement on a new component is written to every copy after the compile: refused on the batch route as well.
	const TSharedPtr<FJsonObject> Placed = Op(TEXT("add_component"), TEXT("Placed"));
	Placed->SetStringField(TEXT("componentClass"), TEXT("SceneComponent"));
	Placed->SetObjectField(TEXT("location"), Fields(TEXT("x"), 25.0, TEXT("y"), 0.0, TEXT("z"), 0.0));
	Refused(TEXT("modify_scs adding a component with a location"), RunWatched(*Bridge, Fixture.A, Batch(Path, Placed)));
	TestNull(TEXT("and nothing is added"), Blueprint->SimpleConstructionScript->FindSCSNode(TEXT("Placed")));

	// Team B's copy, its part moved by hand, no longer follows the part's location: Team A's move goes through, Team A's
	// copy follows it and Team B's stays where it was put.
	if (USceneComponent* HandMoved = PartOf<USceneComponent>(CopyIn(Theirs, Class), TEXT("Part")))
	{
		HandMoved->SetRelativeLocation(FVector(500.0, 0.0, 0.0));
	}
	const TSharedPtr<FJsonObject> Move = Op(TEXT("modify_component"), TEXT("Part"));
	Move->SetObjectField(TEXT("location"), Fields(TEXT("x"), 10.0, TEXT("y"), 0.0, TEXT("z"), 0.0));
	WentThrough(TEXT("modify_scs moving a part Team B's copy moved by hand"), RunWatched(*Bridge, Fixture.A, Batch(Path, Move)));
	const USceneComponent* TheirPart = PartOf<USceneComponent>(CopyIn(Theirs, Class), TEXT("Part"));
	const USceneComponent* OurPart = PartOf<USceneComponent>(CopyIn(Ours, Class), TEXT("Part"));
	TestTrue(TEXT("Team B's copy keeps its own place"), TheirPart && TheirPart->GetRelativeLocation().Equals(FVector(500.0, 0.0, 0.0)));
	TestTrue(TEXT("Team A's copy follows the move"), OurPart && OurPart->GetRelativeLocation().Equals(FVector(10.0, 0.0, 0.0)));

	// The part's rotation, which Team B's copy still follows, is not Team A's to turn.
	const TSharedPtr<FJsonObject> Turn = Op(TEXT("modify_component"), TEXT("Part"));
	Turn->SetObjectField(TEXT("rotation"), Fields(TEXT("pitch"), 0.0, TEXT("yaw"), 45.0, TEXT("roll"), 0.0));
	Refused(TEXT("modify_scs turning a part Team B's copy follows"), RunWatched(*Bridge, Fixture.A, Batch(Path, Turn)));
	const USCS_Node* PartNode = Blueprint->SimpleConstructionScript->FindSCSNode(TEXT("Part"));
	const USceneComponent* PartTemplate = PartNode ? Cast<USceneComponent>(PartNode->ComponentTemplate) : nullptr;
	TestTrue(TEXT("the part's template keeps its rotation"), PartTemplate && PartTemplate->GetRelativeRotation().IsZero());
	TheirPart = PartOf<USceneComponent>(CopyIn(Theirs, Class), TEXT("Part"));
	TestTrue(TEXT("and Team B's copy its own"), TheirPart && TheirPart->GetRelativeRotation().IsZero());

	// Attaching, reparenting and removing a component change the class alone.
	const TSharedPtr<FJsonObject> Attach = Op(TEXT("attach_component"), TEXT("Spare"));
	Attach->SetStringField(TEXT("parentComponent"), TEXT("Part"));
	WentThrough(TEXT("modify_scs attaching a component"), RunWatched(*Bridge, Fixture.A, Batch(Path, Attach)));
	const TSharedPtr<FJsonObject> Reparent = Call(TEXT("reparent_scs_component"), Path, TEXT("Spare"));
	Reparent->SetStringField(TEXT("newParent"), TEXT("Mount"));
	WentThrough(TEXT("reparent_scs_component"), RunWatched(*Bridge, Fixture.A, Reparent));
	WentThrough(TEXT("remove_scs_component"), RunWatched(*Bridge, Fixture.A, Call(TEXT("remove_scs_component"), Path, TEXT("Spare"))));
	TestNull(TEXT("Team B's copy loses the removed component as its class is rebuilt"), PartOf<USceneComponent>(CopyIn(Theirs, Class), TEXT("Spare")));

	// Every component edit of a Blueprint that floats asks its copies for overlaps at level load: Team A's own copy is
	// set, Team B's keeps its own, and so does the class default while Team B's copy follows it.
	UClass* Buoyancy = Cast<UClass>(StaticFindObject(UClass::StaticClass(), nullptr, TEXT("/Script/Water.BuoyancyComponent")));
	UBlueprint* Floater = Buoyancy ? MakeBlueprint(Fixture, TEXT("BP_ScsReachFloat") + Fixture.Root.Right(8), {TEXT("Hull"), TEXT("Spare")}, Buoyancy) : nullptr;
	if (!Floater)
	{
		AddInfo(TEXT("The Water plugin's buoyancy component is not loaded here: a Blueprint that floats is not tried."));
	}
	else
	{
		UClass* const Floats = Floater->GeneratedClass;
		Place(*Ours, Floats, TEXT("ScsReachOwnFloat"));
		Place(*Theirs, Floats, TEXT("ScsReachOtherFloat"));
		WentThrough(TEXT("remove_scs_component on a Blueprint that floats"),
			RunWatched(*Bridge, Fixture.A, Call(TEXT("remove_scs_component"), FMcpPathGateFixture::PathOf(Floater), TEXT("Spare"))));
		const AActor* TheirFloat = CopyIn(Theirs, Floats);
		const AActor* OurFloat = CopyIn(Ours, Floats);
		TestTrue(TEXT("Team B's floating copy keeps its own overlap setting"), TheirFloat && !TheirFloat->bGenerateOverlapEventsDuringLevelStreaming);
		TestTrue(TEXT("Team A's is set"), OurFloat && OurFloat->bGenerateOverlapEventsDuringLevelStreaming);
		TestTrue(TEXT("and the class default Team B's copy follows keeps its own"),
			CastChecked<AActor>(Floats->GetDefaultObject())->bGenerateOverlapEventsDuringLevelStreaming == 0);
	}
	Done();
	return true;
}
#endif
