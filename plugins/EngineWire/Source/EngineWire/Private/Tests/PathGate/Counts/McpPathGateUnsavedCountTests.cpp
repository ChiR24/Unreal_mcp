#include "Tests/PathGate/McpPathGateFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "FileHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Safety/McpSafeOperationsUnsavedLevels.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateUnsavedCountTest, "EngineWire.PathGate.UnsavedCount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateUnsavedCount
{
// manage_level get_current_level as Caller (null: the owner) through the in-process dispatch entry, its reply as the
// handler sent it: the open level, and every unsaved level and asset package the caller is told of.
FMcpCapturedResponse Current(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const TCHAR* Id)
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("action"), TEXT("get_current_level"));
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&Bridge, Id, &Body]() { Bridge.RunHandlerInProcess(Id, TEXT("manage_level"), Body, nullptr); }, false);
}

// What a level load over the open level would refuse, as Caller is told it (bDiscard: with discardUnsaved): the refusal
// text and its details, one string; "\n" when the load would go ahead.
FString Loss(const FMcpCapabilityPrincipal* Caller, const FString& MapPath, bool bDiscard = false)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	TSharedPtr<FJsonObject> Details;
	FString Out = McpSafeOperations::McpRefuseLoadOverUnsavedLevels(MapPath, TEXT("Save them first."), Details, bDiscard) + TEXT("\n");
	if (Details.IsValid())
	{
		FString Json; // the writer replaces what its string held
		FJsonSerializer::Serialize(Details.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json));
		Out += Json;
	}
	return Out;
}

// The reply whole: its message and every field, as one string to compare.
FString Whole(const FMcpCapturedResponse& Reply)
{
	FString Out = Reply.ErrorCode + TEXT("\n") + Reply.Message + TEXT("\n");
	if (Reply.Result.IsValid())
	{
		FString Json; // the writer replaces what its string held
		FJsonSerializer::Serialize(Reply.Result.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json));
		Out += Json;
	}
	return Out;
}

// A level of Folder's team, never saved, and not dirty until the test makes it so.
UWorld* MakeLevel(FMcpPathGateFixture& Fixture, const FString& Folder, const TCHAR* Name)
{
	UPackage* Package = McpCreatePackageOrNull(Folder + TEXT("/") + Name);
	UWorld* World = Package ? UWorld::CreateWorld(EWorldType::Editor, false, FName(Name), Package, true) : nullptr;
	if (World)
	{
		Fixture.Packages.Add(Package);
		Package->SetDirtyFlag(false);
	}
	return World;
}
} // namespace McpPathGateUnsavedCount

// Team A asks for the open level's state, and what loading another level would lose, while Team B leaves 0, 1 and then 2
// levels of its own unsaved. How many levels another team left unsaved moved each count Team A was told (its unsaved
// packages, and how many level packages a load would discard): now Team A's reply is the same each time, names nothing of
// Team B's, and counts only its own. A load is still refused over Team B's unsaved levels alone, in words that count none
// of them, and discardUnsaved drops only Team A's own. The owner's replies still name and count every one.
bool FMcpPathGateUnsavedCountTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateUnsavedCount;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	UWorld* Open = McpHandlerUtils::GetEditorWorldUnheld();
	if (!Bridge || !Open || McpHandlerUtils::IsPlaySessionRunning())
	{
		AddError(TEXT("No editor subsystem or editor level, or Play runs; the unsaved counts cannot be proven here."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	// Given the open level, so get_current_level answers it; Fixture.A alone is held to Team A's folder.
	FMcpCapabilityPrincipal Own = Fixture.A;
	Own.AllowedPathPrefixes = {FPackageName::GetLongPackagePath(Open->GetOutermost()->GetName()), Fixture.TeamA};
	UWorld* Ours = MakeLevel(Fixture, Fixture.TeamA, TEXT("L_UnsavedOurs"));
	UWorld* TheirsOne = MakeLevel(Fixture, Fixture.TeamB, TEXT("L_UnsavedTheirsOne"));
	UWorld* TheirsTwo = MakeLevel(Fixture, Fixture.TeamB, TEXT("L_UnsavedTheirsTwo"));
	const TArray<UWorld*> Levels = {Ours, TheirsOne, TheirsTwo};
	if (!TestFalse(TEXT("a level of each team's"), Levels.Contains(nullptr)))
	{
		for (UWorld* Level : Levels)
		{
			if (Level) Level->DestroyWorld(false);
		}
		return false;
	}
	const FString Elsewhere = Fixture.TeamA + TEXT("/L_UnsavedElsewhere");
	const auto NamesTheirs = [](const FString& Text) { return Text.Contains(TEXT("TeamB")) || Text.Contains(TEXT("Theirs")); };

	// Team B's levels unsaved alone: a load is refused over them, the same words for one as for two.
	TheirsOne->GetOutermost()->SetDirtyFlag(true);
	const FString OnlyTheirsOne = Loss(&Fixture.A, Elsewhere);
	TheirsTwo->GetOutermost()->SetDirtyFlag(true);
	const FString OnlyTheirsTwo = Loss(&Fixture.A, Elsewhere);
	TestTrue(TEXT("a load over Team B's unsaved levels is refused"), OnlyTheirsOne.Contains(TEXT("outside this caller's paths")));
	TestEqual(TEXT("in the same words for two as for one"), OnlyTheirsTwo, OnlyTheirsOne);
	TestFalse(TEXT("naming nothing of Team B's"), NamesTheirs(OnlyTheirsTwo));
	const FString OwnerLoss = Loss(nullptr, Elsewhere);
	TestTrue(TEXT("the owner is told of both"), OwnerLoss.Contains(Fixture.PathOf(TheirsOne)) && OwnerLoss.Contains(Fixture.PathOf(TheirsTwo)));
	// discardUnsaved is the caller's word for its own unsaved levels only: Team B's still refuse Team A's load.
	TestEqual(TEXT("discardUnsaved does not let Team A drop Team B's unsaved levels"), Loss(&Fixture.A, Elsewhere, true), OnlyTheirsTwo);
	TestEqual(TEXT("the owner's discardUnsaved drops them"), Loss(nullptr, Elsewhere, true), FString(TEXT("\n")));

	// Team A's own level unsaved: what it is told is the same whether Team B leaves 0, 1 or 2 levels unsaved.
	TheirsOne->GetOutermost()->SetDirtyFlag(false);
	TheirsTwo->GetOutermost()->SetDirtyFlag(false);
	Ours->GetOutermost()->SetDirtyFlag(true);
	TArray<UPackage*> DirtyLevels;
	FEditorFileUtils::GetDirtyWorldPackages(DirtyLevels);
	if (DirtyLevels.Num() == 1 && DirtyLevels[0] == Ours->GetOutermost())
	{
		TestEqual(TEXT("Team A's discardUnsaved drops its own unsaved level"), Loss(&Fixture.A, Elsewhere, true), FString(TEXT("\n")));
	}
	else
	{
		AddInfo(TEXT("Other levels are unsaved in this editor; discardUnsaved over Team A's own level alone is not checked."));
	}
	const FMcpCapturedResponse None = Current(*Bridge, &Own, TEXT("path-gate-unsaved-none"));
	const FString LossNone = Loss(&Fixture.A, Elsewhere);
	TheirsOne->GetOutermost()->SetDirtyFlag(true);
	const FMcpCapturedResponse One = Current(*Bridge, &Own, TEXT("path-gate-unsaved-one"));
	const FString LossOne = Loss(&Fixture.A, Elsewhere);
	TheirsTwo->GetOutermost()->SetDirtyFlag(true);
	const FMcpCapturedResponse Two = Current(*Bridge, &Own, TEXT("path-gate-unsaved-two"));
	const FString LossTwo = Loss(&Fixture.A, Elsewhere);
	const FMcpCapturedResponse Owner = Current(*Bridge, nullptr, TEXT("path-gate-unsaved-owner"));

	TestTrue(TEXT("get_current_level answers Team A"), None.bCaptured && None.bSuccess);
	TestTrue(TEXT("listing Team A's unsaved level"), Whole(None).Contains(Fixture.PathOf(Ours)));
	TestEqual(TEXT("the same with one of Team B's unsaved"), Whole(One), Whole(None));
	TestEqual(TEXT("and with two"), Whole(Two), Whole(None));
	TestFalse(TEXT("naming nothing of Team B's"), NamesTheirs(Whole(Two)));
	TestTrue(TEXT("a load is refused over Team A's own unsaved level, naming it"), LossNone.Contains(Fixture.PathOf(Ours)));
	TestTrue(TEXT("counting it as one of Team A's"), LossNone.Contains(TEXT("of 1 of this caller's level package(s)")));
	TestEqual(TEXT("the same refusal with one of Team B's unsaved"), LossOne, LossNone);
	TestEqual(TEXT("and with two"), LossTwo, LossNone);

	double OwnerCount = 0;
	TestTrue(TEXT("the owner is told of every unsaved package"), Owner.Result.IsValid() &&
		Owner.Result->TryGetNumberField(TEXT("unsavedPackageCount"), OwnerCount) && OwnerCount >= 3);
	TestTrue(TEXT("Team B's named"), Whole(Owner).Contains(Fixture.PathOf(TheirsOne)) && Whole(Owner).Contains(Fixture.PathOf(TheirsTwo)));

	for (UWorld* Level : Levels)
	{
		Level->GetOutermost()->SetDirtyFlag(false);
		Level->DestroyWorld(false);
	}
	return true;
}
#endif
