// Copyright (c) 2025 EngineWire Contributors
#include "Safety/Undo/McpUndoneBlueprints.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BlueprintActionDatabase.h"
#include "Domains/BlueprintGraph/Code/Tests/McpGraphCodeTestKit.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "ScopedTransaction.h"
#include "Serialization/ArchiveUObject.h"
#include "Testing/McpIsolatedTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpUndoneBlueprintsTest, "EngineWire.Safety.UndoneBlueprints", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace UndoneBlueprintsTest
{
// The variables a compiled function points at, by address alone: a dead one is not looked into.
struct FPointedAt final : public FArchiveUObject
{
	TSet<const FField*> Fields;
	explicit FPointedAt(UFunction& Code)
	{
		ArIsObjectReferenceCollector = true;
		Code.Serialize(*this);
	}
	virtual FArchive& operator<<(UObject*& Object) override { return *this; }
	virtual FArchive& operator<<(FField*& Field) override
	{
		Fields.Add(Field);
		return *this;
	}
};

UBlueprint* Make(UPackage* Package, const TCHAR* Name, const TCHAR* Variable, const FEdGraphPinType& Type)
{
	UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, Name, BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	FBlueprintEditorUtils::AddMemberVariable(Blueprint, Variable, Type);
	McpSafeCompileBlueprint(Blueprint);
	FBlueprintActionDatabase::Get().RefreshAssetActions(Blueprint);
	return Blueprint;
}
} // namespace UndoneBlueprintsTest

// A Blueprint's variable is set by the code of another that was loaded only after the step that is undone began.
bool FMcpUndoneBlueprintsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!McpRequireIsolatedTest(*this)) return false;
	using namespace UndoneBlueprintsTest;
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpUndone_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	FEdGraphPinType Number, Object;
	Number.PinCategory = UEdGraphSchema_K2::PC_Int;
	UBlueprint* Lead = Make(Package, TEXT("BP_UndoneLead"), TEXT("Pace"), Number);
	Object.PinCategory = UEdGraphSchema_K2::PC_Object;
	Object.PinSubCategoryObject = Lead->GeneratedClass;
	UBlueprint* User = Make(Package, TEXT("BP_UndoneUser"), TEXT("Hero"), Object);
	TArray<FString> Taken;
	TestEqual(TEXT("its code is written"), McpGraphCodeTestKit::WriteInto(User, User->UbergraphPages[0], TEXT("(event Custom|Hurry\n  (Class|BPUndoneLead|SetPace 5 (Variables|Default|GetHero)))"), Taken), FString());
	FString Error;
	const bool bCompiled = McpSafeCompileBlueprint(User, &Error);
	TestTrue(TEXT("and compiles: ") + Error, bCompiled);
	const auto Points = [Lead, User]
	{
		UFunction* Code = CastChecked<UBlueprintGeneratedClass>(User->GeneratedClass)->UberGraphFunction;
		return Code && FPointedAt(*Code).Fields.Contains(FindFProperty<FProperty>(Lead->GeneratedClass, TEXT("Pace")));
	};
	TestTrue(TEXT("it points at the variable it sets"), Points());

	Lead->CachedDependents.Remove(User); // not loaded yet
	{
		FScopedTransaction Step(FText::FromString(TEXT("Mcp undone Blueprints test")));
		Lead->Modify();
		FBlueprintEditorUtils::AddMemberVariable(Lead, TEXT("More"), Number);
	}
	Lead->CachedDependents.Add(User); // loaded
	McpSafeCompileBlueprint(Lead);
	TestTrue(TEXT("a compile points it at the new one"), Points());
	TestTrue(TEXT("the step is undone"), GEditor->UndoTransaction(false));
	McpSafeCompileBlueprint(Lead);
	TestTrue(TEXT("and so does the compile after an undo"), Points() && !FindFProperty<FProperty>(Lead->GeneratedClass, TEXT("More")));

	for (UBlueprint* Each : {User, Lead})
	{
		FBlueprintActionDatabase::Get().ClearAssetActions(Each);
		McpLetGoBlueprint(Each);
	}
	Package->MarkAsGarbage();
	return true;
}
#endif
