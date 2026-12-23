#include "Foundation/BridgeHelpers/Blueprints/McpPropCdoComponents.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Domains/SCS/McpSCSHandlers.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#include "UObject/UObjectHash.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateFollowedDefaultsTest, "EngineWire.PathGate.FollowedDefaults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateFollowedDefaults
{
// A level of Folder's team, a world of its own in a package there that is never saved; scratch when bScratch (a
// preview's or a thumbnail's world, which nobody's content is).
UWorld* MakeLevel(FMcpPathGateFixture& Fixture, const FString& Folder, const TCHAR* Name, const bool bScratch = false)
{
	UPackage* Package = McpCreatePackageOrNull(Folder + TEXT("/") + Name);
	if (!Package)
	{
		return nullptr;
	}
	Fixture.Packages.Add(Package);
	if (bScratch)
	{
		Package->SetFlags(RF_Transient);
	}
	return UWorld::CreateWorld(EWorldType::Editor, false, FName(Name), Package, true);
}

// Actor's copy of the Blueprint's "Part".
USceneComponent* PartOf(const AActor* Actor)
{
	return Actor ? static_cast<USceneComponent*>(FindObjectWithOuter(Actor, USceneComponent::StaticClass(), TEXT("Part"))) : nullptr;
}

AActor* Place(UWorld& World, UClass* Class, const TCHAR* Name)
{
	FActorSpawnParameters Params;
	Params.Name = MakeUniqueObjectName(World.PersistentLevel, Class, Name);
	Params.ObjectFlags = RF_Transient;
	return World.SpawnActor<AActor>(Class, FTransform::Identity, Params);
}

// Tool's call as Caller through the in-process dispatch entry (a script step's), its reply captured.
FMcpCapturedResponse RunAs(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal& Caller, const TCHAR* Tool,
	const TSharedPtr<FJsonObject>& Body)
{
	static int32 Count = 0;
	const FString Id = FString::Printf(TEXT("path-gate-followed-%d"), ++Count);
	const McpCapabilityPrincipal::FActiveRequestScope Scope(&Caller);
	return McpCaptureResponse(Id, [&]() { Bridge.RunHandlerInProcess(Id, Tool, Body, nullptr); }, false);
}

TSharedPtr<FJsonObject> Write(const TCHAR* Action, const FString& Blueprint, const TCHAR* ValueKey)
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("action"), Action);
	Body->SetStringField(TEXT("blueprintPath"), Blueprint);
	Body->SetStringField(TEXT("propertyName"), TEXT("InitialLifeSpan"));
	Body->SetNumberField(ValueKey, 42.0);
	return Body;
}
} // namespace McpPathGateFollowedDefaults

// A write to a Blueprint's default that copies placed in another team's level still follow is refused before anything
// changes, on set_property and on edit_variable set_default: the default, the other team's copy and the caller's own
// copy all keep their value, and the refusal names nothing of the other team's. Copies in the caller's own level, and
// copies in scratch, do not hold the write back; another team's level does not hold back that team's own write. A copy
// that follows only fields a write leaves as they are does not hold it back either. A batch of component edits and a
// component added with a transform are refused while a placed copy lies outside. Each refusal says what its write
// counts: only set_property counts the defaults of Blueprints made from this one.
bool FMcpPathGateFollowedDefaultsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateFollowedDefaults;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("the editor subsystem"), Bridge))
	{
		return false;
	}
	FMcpPathGateFixture Fixture;
	const FString Name = TEXT("BP_Followed") + Fixture.Root.Right(8);
	UPackage* Package = McpCreatePackageOrNull(Fixture.TeamA + TEXT("/") + Name);
	Fixture.Packages.Add(Package);
	UBlueprint* Blueprint = Package ? FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, *Name, BPTYPE_Normal,
		UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()) : nullptr;
	UWorld* Ours = MakeLevel(Fixture, Fixture.TeamA, TEXT("L_FollowedOurs"));
	UWorld* Theirs = MakeLevel(Fixture, Fixture.TeamB, TEXT("L_FollowedTheirs"));
	UWorld* Scratch = MakeLevel(Fixture, Fixture.TeamB, TEXT("L_FollowedScratch"), true);
	if (!TestTrue(TEXT("a Blueprint of Team A's and three levels"), Blueprint && Blueprint->GeneratedClass && Ours && Theirs && Scratch))
	{
		return false;
	}
	Fixture.Keep(Blueprint);
	USCS_Node* Part = Blueprint->SimpleConstructionScript->CreateNode(USceneComponent::StaticClass(), TEXT("Part"));
	Blueprint->SimpleConstructionScript->AddNode(Part);
	FKismetEditorUtilities::CompileBlueprint(Blueprint);
	AActor* Default = CastChecked<AActor>(Blueprint->GeneratedClass->GetDefaultObject());
	AActor* Own = Place(*Ours, Blueprint->GeneratedClass, TEXT("FollowedOwn"));
	AActor* Other = Place(*Theirs, Blueprint->GeneratedClass, TEXT("FollowedOther"));
	AActor* Preview = Place(*Scratch, Blueprint->GeneratedClass, TEXT("FollowedPreview"));
	if (TestTrue(TEXT("a copy in each level"), Own && Other && Preview))
	{
		{
			const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
			TestTrue(TEXT("Team A's write would go on to Team B's copy"), McpPropertyCdoComponents::ReachesOutsideCaller({Own, Other}));
			TestFalse(TEXT("not to its own"), McpPropertyCdoComponents::ReachesOutsideCaller({Own}));
			TestFalse(TEXT("nor to a copy in scratch"), McpPropertyCdoComponents::ReachesOutsideCaller({Own, Preview}));
		}
		{
			const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.B);
			TestFalse(TEXT("Team B's copy is Team B's own"), McpPropertyCdoComponents::ReachesOutsideCaller({Other}));
		}
		TestFalse(TEXT("an unrestricted caller reaches every copy"), McpPropertyCdoComponents::ReachesOutsideCaller({Own, Other}));

		const FString Path = FMcpPathGateFixture::PathOf(Blueprint);
		for (const TPair<const TCHAR*, const TCHAR*>& Route : {TPair<const TCHAR*, const TCHAR*>(TEXT("inspect"), TEXT("set_property")),
			TPair<const TCHAR*, const TCHAR*>(TEXT("manage_blueprint"), TEXT("set_default"))})
		{
			const TCHAR* const ValueKey = FCString::Strcmp(Route.Value, TEXT("set_property")) == 0 ? TEXT("value") : TEXT("propertyValue");
			const FMcpCapturedResponse Reply = RunAs(*Bridge, Fixture.A, Route.Key, Write(Route.Value, Path, ValueKey));
			const FString What = FString::Printf(TEXT("%s.%s"), Route.Key, Route.Value);
			TestTrue(What + TEXT(" answers"), Reply.bCaptured);
			TestEqual(What + TEXT(" is refused for the copy outside"), Reply.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
			TestFalse(What + TEXT(" naming nothing of Team B's"), Reply.Message.Contains(TEXT("TeamB")) || Reply.Message.Contains(TEXT("L_Followed")));
			// Each refusal claims only what its write counts: Blueprints made from this one only where set_property does.
			TestEqual(What + TEXT(" says what it counts"), Reply.Message.Contains(TEXT("Blueprint made from")),
				FCString::Strcmp(Route.Value, TEXT("set_property")) == 0);
			TestEqual(What + TEXT(" leaves the default"), Default->InitialLifeSpan, 0.0f);
			TestEqual(What + TEXT(" and Team B's copy"), Other->InitialLifeSpan, 0.0f);
			TestEqual(What + TEXT(" and Team A's own copy"), Own->InitialLifeSpan, 0.0f);
		}

		// A batch of component edits, and a component added with a transform, are refused before anything changes: every
		// placed copy follows them, and Team B's lies outside Team A's paths. The part stays where it was, and no component
		// is added.
		const TSharedPtr<FJsonObject> Where = MakeShared<FJsonObject>();
		Where->SetNumberField(TEXT("x"), 25.0);
		Where->SetNumberField(TEXT("y"), 0.0);
		Where->SetNumberField(TEXT("z"), 0.0);
		const TSharedPtr<FJsonObject> Edit = MakeShared<FJsonObject>();
		Edit->SetStringField(TEXT("type"), TEXT("modify_component"));
		Edit->SetStringField(TEXT("componentName"), TEXT("Part"));
		const TSharedPtr<FJsonObject> Placed = MakeShared<FJsonObject>();
		Placed->SetObjectField(TEXT("location"), Where);
		Edit->SetObjectField(TEXT("transform"), Placed);
		const TSharedPtr<FJsonObject> Batch = MakeShared<FJsonObject>();
		Batch->SetStringField(TEXT("action"), TEXT("modify_scs"));
		Batch->SetStringField(TEXT("blueprintPath"), Path);
		Batch->SetArrayField(TEXT("operations"), {MakeShared<FJsonValueObject>(Edit)});
		Batch->SetBoolField(TEXT("save"), false);
		const TSharedPtr<FJsonObject> Add = MakeShared<FJsonObject>();
		Add->SetStringField(TEXT("action"), TEXT("add_scs_component"));
		Add->SetStringField(TEXT("blueprintPath"), Path);
		Add->SetStringField(TEXT("componentClass"), TEXT("SceneComponent"));
		Add->SetStringField(TEXT("componentName"), TEXT("Extra"));
		Add->SetObjectField(TEXT("location"), Where);
		Add->SetBoolField(TEXT("save"), false);
		for (const TSharedPtr<FJsonObject>& Body : {Batch, Add})
		{
			const FMcpCapturedResponse Reply = RunAs(*Bridge, Fixture.A, TEXT("manage_blueprint"), Body);
			const FString What = Body->GetStringField(TEXT("action"));
			TestEqual(What + TEXT(" is refused for the copy outside"), Reply.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
			TestFalse(What + TEXT(" naming nothing of Team B's"), Reply.Message.Contains(TEXT("TeamB")) || Reply.Message.Contains(TEXT("L_Followed")));
			TestFalse(What + TEXT(" claiming no Blueprint made from this one, which it does not count"), Reply.Message.Contains(TEXT("Blueprint made from")));
		}
		TestTrue(TEXT("the part's template stays where it was"), Part->ComponentTemplate && CastChecked<USceneComponent>(Part->ComponentTemplate)->GetRelativeLocation().IsZero());
		TestTrue(TEXT("and Team B's copy too"), PartOf(Other) && PartOf(Other)->GetRelativeLocation().IsZero());
		TestFalse(TEXT("and no component was added"), Blueprint->SimpleConstructionScript->GetAllNodes().ContainsByPredicate(
			[](const USCS_Node* Node) { return Node && Node->GetVariableName() == TEXT("Extra"); }));

		// edit_scs set_transform follows only the fields it changes: Team B's copy, moved by hand but keeping the default
		// rotation and scale, does not hold back Team A's move of the part, and keeps its own place; Team A's copy follows.
		if (USceneComponent* HandMoved = PartOf(Other)) { HandMoved->SetRelativeLocation(FVector(500.0, 0.0, 0.0)); }
		const TSharedPtr<FJsonObject> To = MakeShared<FJsonObject>();
		To->SetNumberField(TEXT("x"), 10.0);
		To->SetNumberField(TEXT("y"), 0.0);
		To->SetNumberField(TEXT("z"), 0.0);
		const TSharedPtr<FJsonObject> Move = MakeShared<FJsonObject>();
		Move->SetObjectField(TEXT("location"), To);
		TSharedPtr<FJsonObject> Moved;
		{
			TGuardValue<bool> Unsaved(FSCSHandlers::bSaveScsChanges, false);
			const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
			Moved = FSCSHandlers::SetSCSComponentTransform(Path, TEXT("Part"), Move);
		}
		TestTrue(TEXT("set_transform moving the part runs for Team A"), Moved.IsValid() && Moved->GetBoolField(TEXT("success")));
		const auto CopyIn = [Blueprint](const UWorld* World) -> const USceneComponent*
		{
			for (const AActor* Actor : World->PersistentLevel->Actors)
			{
				if (IsValid(Actor) && Actor->GetClass() == Blueprint->GeneratedClass) { return PartOf(Actor); }
			}
			return nullptr;
		};
		const USceneComponent* TheirPart = CopyIn(Theirs);
		const USceneComponent* OurPart = CopyIn(Ours);
		TestTrue(TEXT("Team B's copy keeps its own place"), TheirPart && TheirPart->GetRelativeLocation().Equals(FVector(500.0, 0.0, 0.0)));
		TestTrue(TEXT("Team A's copy follows the move"), OurPart && OurPart->GetRelativeLocation().Equals(FVector(10.0, 0.0, 0.0)));
	}
	Ours->DestroyWorld(false);
	Theirs->DestroyWorld(false);
	Scratch->DestroyWorld(false);
	return true;
}
#endif
