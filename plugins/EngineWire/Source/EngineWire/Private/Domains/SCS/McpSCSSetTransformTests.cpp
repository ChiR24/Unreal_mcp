// McpSCSSetTransformTests.cpp — edit_scs set_transform asked for the transform a component has: nothing is written, so a
// child Blueprint goes on following its parent; asked for another one, the child keeps an override of its own.

#include "Domains/SCS/McpSCSHandlers.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/InheritableComponentHandler.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSCSSetTransformTest, "EngineWire.SCS.SetTransform",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSCSSetTransformTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpPathGateFixture Fixture; // for its folders and its cleaning up: no caller is active here
	const auto Make = [&Fixture](const TCHAR* Name, UClass* Of) -> UBlueprint*
	{
		UPackage* Package = McpCreatePackageOrNull(Fixture.TeamA + TEXT("/") + Name);
		Fixture.Packages.Add(Package);
		UBlueprint* Blueprint = Package ? FKismetEditorUtilities::CreateBlueprint(Of, Package, Name, BPTYPE_Normal,
			UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()) : nullptr;
		if (Blueprint)
		{
			Fixture.Keep(Blueprint);
		}
		return Blueprint;
	};
	UBlueprint* Parent = Make(TEXT("BP_PartParent"), AActor::StaticClass());
	if (!TestNotNull(TEXT("a Blueprint"), Parent))
	{
		return false;
	}
	USCS_Node* Part = Parent->SimpleConstructionScript->CreateNode(USceneComponent::StaticClass(), TEXT("Part"));
	Parent->SimpleConstructionScript->GetDefaultSceneRootNode()->AddChildNode(Part);
	CastChecked<USceneComponent>(Part->ComponentTemplate)->SetRelativeLocation_Direct(FVector(10.0, 0.0, 0.0));
	FKismetEditorUtilities::CompileBlueprint(Parent);
	UBlueprint* Child = Make(TEXT("BP_PartChild"), Parent->GeneratedClass);
	if (!TestNotNull(TEXT("and a child of it"), Child))
	{
		return false;
	}
	const auto MoveTo = [Child](double X)
	{
		const TSharedPtr<FJsonObject> Place = MakeShared<FJsonObject>();
		Place->SetNumberField(TEXT("x"), X);
		Place->SetNumberField(TEXT("y"), 0.0);
		Place->SetNumberField(TEXT("z"), 0.0);
		const TSharedPtr<FJsonObject> Transform = MakeShared<FJsonObject>();
		Transform->SetObjectField(TEXT("location"), Place);
		TGuardValue<bool> Unsaved(FSCSHandlers::bSaveScsChanges, false);
		return FSCSHandlers::SetSCSComponentTransform(FMcpPathGateFixture::PathOf(Child), TEXT("Part"), Transform);
	};
	const auto Override = [Child, Part]() -> const USceneComponent*
	{
		UInheritableComponentHandler* Own = Child->GetInheritableComponentHandler(false);
		return Own ? Cast<USceneComponent>(Own->GetOverridenComponentTemplate(FComponentKey(Part))) : nullptr;
	};
	Child->GetOutermost()->SetDirtyFlag(false);
	const TSharedPtr<FJsonObject> Stands = MoveTo(10.0);
	TestTrue(TEXT("asked for the place the part has: done, and nothing compiled"), Stands.IsValid() && Stands->GetBoolField(TEXT("success")) && !Stands->GetBoolField(TEXT("compiled")));
	TestNull(TEXT("the child has no part of its own, so it follows its parent"), Override());
	TestFalse(TEXT("and there is nothing to save"), Child->GetOutermost()->IsDirty());
	const TSharedPtr<FJsonObject> Moved = MoveTo(25.0);
	TestTrue(TEXT("asked for another place: moved"), Moved.IsValid() && Moved->GetBoolField(TEXT("success")));
	TestTrue(TEXT("by a part of the child's own"), Override() && Override()->GetRelativeLocation().Equals(FVector(25.0, 0.0, 0.0)));
	TestTrue(TEXT("the parent's stays"), CastChecked<USceneComponent>(Part->ComponentTemplate)->GetRelativeLocation().Equals(FVector(10.0, 0.0, 0.0)));
	return true;
}
#endif
