#include "Domains/AssetWorkflow/Structs/McpAssetStructsShared.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Kismet2/StructureEditorUtils.h"
#include "Misc/AutomationTest.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateStructReachTest, "EngineWire.PathGate.StructReach",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateStructReach
{
FEdGraphPinType StructPin(UUserDefinedStruct* Struct)
{
	FEdGraphPinType Type;
	Type.PinCategory = UEdGraphSchema_K2::PC_Struct;
	Type.PinSubCategoryObject = Struct;
	return Type;
}

// A struct of Folder's team, holding the one member the engine gives a new struct and, with Held, a member of Held's type.
UUserDefinedStruct* MakeStruct(FMcpPathGateFixture& Fixture, const FString& Folder, const FString& Name, UUserDefinedStruct* Held = nullptr)
{
	UPackage* Package = McpCreatePackageOrNull(Folder + TEXT("/") + Name);
	UUserDefinedStruct* Struct = Package ? FStructureEditorUtils::CreateUserDefinedStruct(Package, FName(*Name),
		RF_Public | RF_Standalone | RF_Transactional) : nullptr;
	if (!Struct)
	{
		return nullptr;
	}
	Fixture.Packages.Add(Package);
	Fixture.Keep(Struct);
	if (Held)
	{
		FStructureEditorUtils::AddVariable(Struct, StructPin(Held));
	}
	return Struct;
}

// An actor Blueprint of Folder's team with a variable of Held's type, compiled, so its class holds the struct.
UBlueprint* MakeHolder(FMcpPathGateFixture& Fixture, const FString& Folder, const FString& Name, UUserDefinedStruct* Held)
{
	UPackage* Package = McpCreatePackageOrNull(Folder + TEXT("/") + Name);
	UBlueprint* Blueprint = Package && Held ? FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, *Name,
		BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()) : nullptr;
	if (!Blueprint)
	{
		return nullptr;
	}
	Fixture.Packages.Add(Package);
	Fixture.Keep(Blueprint);
	FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Held"), StructPin(Held));
	FKismetEditorUtilities::CompileBlueprint(Blueprint);
	return Blueprint;
}

bool Holds(const UBlueprint* Blueprint)
{
	return Blueprint && Blueprint->GeneratedClass && FindFProperty<FStructProperty>(Blueprint->GeneratedClass, TEXT("Held"));
}

// Body as Caller's manage_asset call through the in-process dispatch entry (a script step's), its reply captured.
FMcpCapturedResponse RunAs(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal& Caller, const TSharedPtr<FJsonObject>& Body)
{
	static int32 Count = 0;
	const FString Id = FString::Printf(TEXT("path-gate-struct-reach-%d"), ++Count);
	const McpCapabilityPrincipal::FActiveRequestScope Scope(&Caller);
	return McpCaptureResponse(Id, [&]() { Bridge.RunHandlerInProcess(Id, TEXT("manage_asset"), Body, nullptr); }, false);
}

// An edit that must be refused.
struct FRefusedEdit
{
	const TCHAR* Action;
	UUserDefinedStruct* Struct;
};

// Action on Struct, unsaved; add_struct_member adds a float named Extra.
TSharedPtr<FJsonObject> Edit(const TCHAR* Action, const UUserDefinedStruct* Struct)
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("action"), Action);
	Body->SetStringField(TEXT("structPath"), Struct->GetPathName());
	Body->SetStringField(TEXT("memberName"), TEXT("Extra"));
	Body->SetStringField(TEXT("memberType"), TEXT("float"));
	Body->SetBoolField(TEXT("save"), false);
	return Body;
}
} // namespace McpPathGateStructReach

// A struct edit Team A makes to its own struct is refused before anything changes when the edit would reach Team B's
// content: a Team B Blueprint with a variable of the struct's type, or a Team B struct holding it through another struct
// of Team A's. add_struct_member, refresh_struct_dependencies, recompile_struct and delete_struct are each refused with
// PATH_NOT_PERMITTED naming nothing of Team B's (delete_struct no longer counts the users it would break); the struct keeps
// its members and stays, and neither Team B's Blueprint nor its struct, nor Team A's struct, is dirtied. An edit to a
// struct only Team A's own Blueprint uses goes through.
bool FMcpPathGateStructReachTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateStructReach;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("the editor subsystem"), Bridge))
	{
		return false;
	}
	FMcpPathGateFixture Fixture;
	const FString Tag = Fixture.Root.Right(8);
	UUserDefinedStruct* Used = MakeStruct(Fixture, Fixture.TeamA, TEXT("S_ReachUsed") + Tag);
	UUserDefinedStruct* Own = MakeStruct(Fixture, Fixture.TeamA, TEXT("S_ReachOwn") + Tag);
	UUserDefinedStruct* Deep = MakeStruct(Fixture, Fixture.TeamA, TEXT("S_ReachDeep") + Tag);
	UUserDefinedStruct* Middle = MakeStruct(Fixture, Fixture.TeamA, TEXT("S_ReachMiddle") + Tag, Deep);
	UUserDefinedStruct* Outer = MakeStruct(Fixture, Fixture.TeamB, TEXT("S_ReachOuter") + Tag, Middle);
	UBlueprint* Theirs = MakeHolder(Fixture, Fixture.TeamB, TEXT("BP_ReachTheirs") + Tag, Used);
	UBlueprint* Ours = MakeHolder(Fixture, Fixture.TeamA, TEXT("BP_ReachOurs") + Tag, Own);
	if (!TestTrue(TEXT("Team A's structs, Team B's struct and a Blueprint of each team's"), Used && Own && Deep && Middle && Outer) ||
		!TestTrue(TEXT("each Blueprint's class holds its struct"), Holds(Theirs) && Holds(Ours)))
	{
		return false;
	}
	for (UObject* Each : TArray<UObject*>{Used, Outer, Theirs})
	{
		Each->GetOutermost()->SetDirtyFlag(false);
	}
	const int32 UsedMembers = FStructureEditorUtils::GetVarDesc(Used).Num();
	const int32 OwnMembers = FStructureEditorUtils::GetVarDesc(Own).Num();
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		TestTrue(TEXT("Team A's edit of the struct Team B's Blueprint uses reaches outside"), StructEditReachesOutsideCaller(Used));
		TestTrue(TEXT("and of the struct Team B's struct holds through Team A's"), StructEditReachesOutsideCaller(Deep));
		TestFalse(TEXT("not of the struct only Team A's Blueprint uses"), StructEditReachesOutsideCaller(Own));
	}
	TestFalse(TEXT("an unrestricted caller's edit reaches nothing outside"), StructEditReachesOutsideCaller(Used));

	const FRefusedEdit Refused[] = {{TEXT("add_struct_member"), Used}, {TEXT("refresh_struct_dependencies"), Used},
		{TEXT("recompile_struct"), Used}, {TEXT("delete_struct"), Used}, {TEXT("add_struct_member"), Deep}};
	for (const FRefusedEdit& Each : Refused)
	{
		const FMcpCapturedResponse Reply = RunAs(*Bridge, Fixture.A, Edit(Each.Action, Each.Struct));
		const FString What = FString::Printf(TEXT("%s on %s"), Each.Action, *Each.Struct->GetName());
		TestTrue(What + TEXT(" answers"), Reply.bCaptured);
		TestEqual(What + TEXT(" is refused for the user outside"), Reply.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
		TestFalse(What + TEXT(" naming or counting nothing of Team B's"), Reply.Message.Contains(TEXT("TeamB")) ||
			Reply.Message.Contains(Theirs->GetName()) || Reply.Message.Contains(Outer->GetName()) || Reply.Message.Contains(TEXT("1")));
	}
	TestTrue(TEXT("the struct stays"), IsValid(Used));
	TestEqual(TEXT("and keeps its members"), FStructureEditorUtils::GetVarDesc(Used).Num(), UsedMembers);
	TestFalse(TEXT("Team B's Blueprint is not dirtied"), Theirs->GetOutermost()->IsDirty());
	TestFalse(TEXT("nor Team B's struct"), Outer->GetOutermost()->IsDirty());
	TestFalse(TEXT("nor Team A's struct"), Used->GetOutermost()->IsDirty());

	const FMcpCapturedResponse Added = RunAs(*Bridge, Fixture.A, Edit(TEXT("add_struct_member"), Own));
	TestTrue(TEXT("Team A adds a member to the struct only its own Blueprint uses"), Added.bCaptured && Added.bSuccess);
	TestEqual(TEXT("and the struct holds it"), FStructureEditorUtils::GetVarDesc(Own).Num(), OwnMembers + 1);
	TestFalse(TEXT("Team B's Blueprint is still not dirtied"), Theirs->GetOutermost()->IsDirty());
	return true;
}
#endif
