#include "Domains/Blueprint/Variables/McpBPVariableObjectDefault.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Requests/McpUndoLedger.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Security/McpWriteBarrier.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateVariableReachTest, "EngineWire.PathGate.VariableReach",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateVariableReach
{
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
const AActor* CopyIn(const UWorld* World, const UClass* Class)
{
	for (const AActor* Actor : World->PersistentLevel->Actors)
	{
		if (IsValid(Actor) && Actor->GetClass() == Class)
		{
			return Actor;
		}
	}
	return nullptr;
}

// True when Holder has the vector variable Name and it holds Expected.
bool Holds(const UObject* Holder, const TCHAR* Name, const FVector& Expected)
{
	const FStructProperty* Property = Holder ? FindFProperty<FStructProperty>(Holder->GetClass(), Name) : nullptr;
	return Property && Property->Struct == TBaseStructure<FVector>::Get() &&
		Property->ContainerPtrToValuePtr<FVector>(Holder)->Equals(Expected);
}

// manage_blueprint add_variable as Caller in a request bracket as a dispatch opens one, the write barrier watching it,
// and its reply as the funnel sends it: a change outside the caller's paths turns it into the barrier's refusal. The
// Blueprint is not written to disk.
FMcpCapturedResponse AddVariable(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal& Caller, const FString& Blueprint,
	const TCHAR* Name, const TSharedPtr<FJsonValue>& Default)
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("action"), TEXT("add_variable"));
	Body->SetStringField(TEXT("blueprintPath"), Blueprint);
	Body->SetStringField(TEXT("variableName"), Name);
	Body->SetStringField(TEXT("variableType"), TEXT("Vector"));
	Body->SetField(TEXT("defaultValue"), Default);
	static int32 Count = 0;
	const FString Id = FString::Printf(TEXT("path-gate-variable-reach-%d"), ++Count);
	const FMcpDeferAssetSaves Unsaved;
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
} // namespace McpPathGateVariableReach

// A held caller's new variable takes its default to the Blueprint's placed copies through the compile that adds it, an
// object or array default ({x,y,z}) as a default given as text does, so a copy in another team's level takes it as its
// class is rebuilt and nothing is written to that copy afterwards. The add goes through in that one compile, with no
// refusal and no second compile after it, and both spellings of one value end the same way.
bool FMcpPathGateVariableReachTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateVariableReach;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("the editor subsystem"), Bridge))
	{
		return false;
	}
	FMcpPathGateFixture Fixture;
	const FString Name = TEXT("BP_VariableReach") + Fixture.Root.Right(8);
	UPackage* Package = McpCreatePackageOrNull(Fixture.TeamA + TEXT("/") + Name);
	UBlueprint* Blueprint = Package ? FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, *Name, BPTYPE_Normal,
		UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()) : nullptr;
	if (Package)
	{
		Fixture.Packages.Add(Package);
	}
	UWorld* Ours = MakeLevel(Fixture, Fixture.TeamA, TEXT("L_VariableReachOurs"));
	UWorld* Theirs = MakeLevel(Fixture, Fixture.TeamB, TEXT("L_VariableReachTheirs"));
	const auto Done = [Ours, Theirs]()
	{
		for (UWorld* World : {Ours, Theirs})
		{
			if (World) { World->DestroyWorld(false); }
		}
	};
	if (!TestTrue(TEXT("a Blueprint of Team A's and a level of each team's"), Blueprint && Blueprint->GeneratedClass && Ours && Theirs))
	{
		Done();
		return false;
	}
	Fixture.Keep(Blueprint);
	Place(*Ours, Blueprint->GeneratedClass, TEXT("VariableReachOwn"));
	Place(*Theirs, Blueprint->GeneratedClass, TEXT("VariableReachOther"));
	const FString Path = FMcpPathGateFixture::PathOf(Blueprint);

	const TSharedPtr<FJsonObject> Offset = MakeShared<FJsonObject>();
	Offset->SetNumberField(TEXT("x"), 1.0);
	Offset->SetNumberField(TEXT("y"), 2.0);
	Offset->SetNumberField(TEXT("z"), 3.0);
	// Each full compile of the Blueprint; the skeleton regenerated as a variable goes in is not one.
	int32 Compiles = 0;
	const FDelegateHandle Counting = Blueprint->OnCompiled().AddLambda([&Compiles](UBlueprint*) { ++Compiles; });
	const FMcpCapturedResponse Added = AddVariable(*Bridge, Fixture.A, Path, TEXT("Offset"), MakeShared<FJsonValueObject>(Offset));
	const int32 ObjectCompiles = Compiles;
	TestTrue(TEXT("add_variable answers"), Added.bCaptured);
	TestTrue(FString::Printf(TEXT("an {x,y,z} default goes through for Team A, nothing of Team B's written (%s)"), *Added.Message), Added.bSuccess);
	TestFalse(TEXT("naming nothing of Team B's"), Added.Message.Contains(TEXT("TeamB")) || Added.Message.Contains(TEXT("L_VariableReach")));
	// A full compile moves a variable's DefaultValue text onto the class default and empties it on the variable, so the
	// value is read where the compile put it: on the class default and on each copy.
	TestTrue(TEXT("the variable is on the Blueprint"), Blueprint->NewVariables.ContainsByPredicate(
		[](const FBPVariableDescription& Each) { return Each.VarName == TEXT("Offset"); }));
	TestEqual(TEXT("one compile gives it to the class default and every copy, and none follows it"), ObjectCompiles, 1);
	TestTrue(TEXT("the class default holds the default"), Holds(Blueprint->GeneratedClass->GetDefaultObject(), TEXT("Offset"), FVector(1.0, 2.0, 3.0)));
	TestTrue(TEXT("Team B's copy takes it from its rebuilt class"), Holds(CopyIn(Theirs, Blueprint->GeneratedClass), TEXT("Offset"), FVector(1.0, 2.0, 3.0)));
	TestTrue(TEXT("and Team A's"), Holds(CopyIn(Ours, Blueprint->GeneratedClass), TEXT("Offset"), FVector(1.0, 2.0, 3.0)));

	// The same kind of value given as text went through before; both spellings now end the same way.
	const FMcpCapturedResponse Spelled = AddVariable(*Bridge, Fixture.A, Path, TEXT("Aim"), MakeShared<FJsonValueString>(TEXT("(X=4,Y=5,Z=6)")));
	Blueprint->OnCompiled().Remove(Counting);
	TestTrue(FString::Printf(TEXT("a default given as text goes through too (%s)"), *Spelled.Message), Spelled.bSuccess);
	TestEqual(TEXT("in one compile as well"), Compiles - ObjectCompiles, 1);
	TestTrue(TEXT("and Team B's copy takes it the same way"), Holds(CopyIn(Theirs, Blueprint->GeneratedClass), TEXT("Aim"), FVector(4.0, 5.0, 6.0)));
	Done();
	return true;
}
#endif
