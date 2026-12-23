#include "Tests/PathGate/McpPathGateFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateLevelCountTest, "EngineWire.PathGate.LevelCount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateLevelCount
{
// Tool's Action as Caller (null: the owner) through the in-process dispatch entry, its reply as the handler sent it.
FMcpCapturedResponse Ask(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const TCHAR* Tool, const TCHAR* Action,
	const FString& Id)
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("action"), Action);
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&Bridge, &Id, Tool, &Body]() { Bridge.RunHandlerInProcess(Id, Tool, Body, nullptr); }, false);
}

// The reply whole: whether it succeeded, its code, message and every field, as one string to compare.
const TCHAR* const NotAnswered = TEXT("NOT ANSWERED");
FString Whole(const FMcpCapturedResponse& Reply)
{
	FString Out = (Reply.bCaptured && Reply.bSuccess ? TEXT("answered") : NotAnswered) + FString(TEXT("\n")) + Reply.ErrorCode + TEXT("\n") + Reply.Message + TEXT("\n");
	if (Reply.Result.IsValid())
	{
		FString Json; // the writer replaces what its string held
		FJsonSerializer::Serialize(Reply.Result.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json));
		Out += Json;
	}
	return Out;
}

// What the open level's readers tell Caller, one string per reader, joined. get_world_settings adds its level fields
// from the same place as get_level_details (McpAppendLevelDetails), beside the shader compiler's state, which moves.
FString Readers(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const TCHAR* Step)
{
	const FString Id = FString::Printf(TEXT("path-gate-level-count-%s"), Step);
	return Whole(Ask(Bridge, Caller, TEXT("inspect"), TEXT("get_level_details"), Id + TEXT("-details"))) + TEXT("\n") +
		Whole(Ask(Bridge, Caller, TEXT("manage_level_structure"), TEXT("get_level_structure_info"), Id + TEXT("-structure")));
}

// A number field of a reply, -1 where there is none.
double Number(const FMcpCapturedResponse& Reply, const TCHAR* Field)
{
	double Value = -1;
	return Reply.Result.IsValid() && Reply.Result->TryGetNumberField(Field, Value) ? Value : -1;
}

// A level of Folder's team, never saved, holding Actors plain actors.
UWorld* LevelWithActors(FMcpPathGateFixture& Fixture, const FString& Folder, const TCHAR* Name, int32 Actors)
{
	UPackage* Package = McpCreatePackageOrNull(Folder + TEXT("/") + Name);
	UWorld* World = Package ? UWorld::CreateWorld(EWorldType::Editor, false, FName(Name), Package, true) : nullptr;
	if (!World)
	{
		return nullptr;
	}
	Fixture.Packages.Add(Package);
	for (int32 Index = 0; Index < Actors; ++Index)
	{
		World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity);
	}
	Package->SetDirtyFlag(false);
	return World;
}

// Level streamed into Open as a sublevel is (McpPathGateStreamIn), and Open lists it among its streaming levels (never
// loaded through that entry, which goes again when the level streams out).
ULevelStreamingDynamic* StreamIn(UWorld* Level, UWorld* Open)
{
	McpPathGateStreamIn(*Open, *Level);
	ULevelStreamingDynamic* Entry = NewObject<ULevelStreamingDynamic>(Open, NAME_None, RF_Transient);
	Entry->SetWorldAssetByPackageName(Level->GetOutermost()->GetFName());
	Open->AddStreamingLevel(Entry);
	return Entry;
}

void StreamOut(UWorld* Level, UWorld* Open, ULevelStreamingDynamic* Entry)
{
	Open->RemoveStreamingLevel(Entry);
	McpPathGateStreamOut(*Open, *Level);
}
} // namespace McpPathGateLevelCount

// Team B's levels, of one and two actors, are streamed into the open level beside Team A's work, and one of them is made
// the current level. What get_level_details, get_world_settings and get_level_structure_info tell Team A (actorCount,
// streamingLevelCount, loadedStreamingLevelCount, sublevelCount) counted Team B's actors and sublevels, and
// get_current_level and get_summary counted the actors of Team B's level when it was current, named it and said whether
// it was saved. Now Team A's replies are the same however many of Team B's levels and actors there are, and name nothing of
// them; the owner's still count them.
bool FMcpPathGateLevelCountTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateLevelCount;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	UWorld* Open = McpHandlerUtils::GetEditorWorldUnheld();
	if (!Bridge || !Open || McpHandlerUtils::IsPlaySessionRunning())
	{
		AddError(TEXT("No editor subsystem or editor level, or Play runs; the level counts cannot be proven here."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	FMcpCapabilityPrincipal Own = Fixture.A;
	Own.AllowedPathPrefixes = {Open->GetOutermost()->GetName(), Fixture.TeamA}; // the open map alone, not its folder
	UWorld* TheirsOne = LevelWithActors(Fixture, Fixture.TeamB, TEXT("L_CountTheirsOne"), 1);
	UWorld* TheirsTwo = LevelWithActors(Fixture, Fixture.TeamB, TEXT("L_CountTheirsTwo"), 2);
	if (!TestTrue(TEXT("two levels of Team B's"), TheirsOne && TheirsTwo))
	{
		if (TheirsOne) TheirsOne->DestroyWorld(false);
		if (TheirsTwo) TheirsTwo->DestroyWorld(false);
		return false;
	}
	const auto NamesTheirs = [](const FString& Text) { return Text.Contains(TEXT("TeamB")) || Text.Contains(TEXT("L_CountTheirs")); };

	// The open level's readers, with none, one and two of Team B's levels streamed in.
	const FString None = Readers(*Bridge, &Own, TEXT("none"));
	const double OwnerNone = Number(Ask(*Bridge, nullptr, TEXT("inspect"), TEXT("get_level_details"), TEXT("path-gate-level-count-owner-none")), TEXT("actorCount"));
	ULevelStreamingDynamic* EntryOne = StreamIn(TheirsOne, Open);
	const FString One = Readers(*Bridge, &Own, TEXT("one"));
	ULevelStreamingDynamic* EntryTwo = StreamIn(TheirsTwo, Open);
	const FString Two = Readers(*Bridge, &Own, TEXT("two"));
	const FMcpCapturedResponse OwnerTwo = Ask(*Bridge, nullptr, TEXT("manage_level_structure"), TEXT("get_level_structure_info"), TEXT("path-gate-level-count-owner-two"));
	const double OwnerActors = Number(Ask(*Bridge, nullptr, TEXT("inspect"), TEXT("get_level_details"), TEXT("path-gate-level-count-owner-actors")), TEXT("actorCount"));
	TestFalse(TEXT("Team A's readers answer"), (None + One + Two).Contains(NotAnswered));
	TestEqual(TEXT("the same with one of Team B's levels streamed in"), One, None);
	TestEqual(TEXT("and with two"), Two, None);
	TestFalse(TEXT("naming nothing of Team B's"), NamesTheirs(Two));
	TestFalse(TEXT("nor the world's unbuilt lighting, which counts Team B's levels too"), None.Contains(TEXT("unbuiltLightingObjects")));
	TestTrue(TEXT("the owner counts Team B's three actors"), OwnerNone >= 0 && OwnerActors >= OwnerNone + 3);
	TestTrue(TEXT("and both its sublevels"), Whole(OwnerTwo).Contains(TEXT("L_CountTheirsOne")) && Whole(OwnerTwo).Contains(TEXT("L_CountTheirsTwo")));

	// Team B's level made current: Team A is told neither its name, how many actors it holds nor whether it is saved; the
	// path of it the handler gives is replaced as the reply leaves.
	ULevel* const Previous = Open->GetCurrentLevel();
	Open->SetCurrentLevel(TheirsOne->PersistentLevel);
	const FString CurrentOne = Whole(Ask(*Bridge, &Own, TEXT("manage_level"), TEXT("get_current_level"), TEXT("path-gate-level-count-current-one"))) +
		Whole(Ask(*Bridge, &Own, TEXT("manage_level"), TEXT("get_summary"), TEXT("path-gate-level-count-summary-one")));
	const double OwnerCurrent = Number(Ask(*Bridge, nullptr, TEXT("manage_level"), TEXT("get_current_level"), TEXT("path-gate-level-count-current-owner")), TEXT("actorCount"));
	Open->SetCurrentLevel(TheirsTwo->PersistentLevel);
	TheirsTwo->GetOutermost()->SetDirtyFlag(true);
	const FString CurrentTwo = Whole(Ask(*Bridge, &Own, TEXT("manage_level"), TEXT("get_current_level"), TEXT("path-gate-level-count-current-two"))) +
		Whole(Ask(*Bridge, &Own, TEXT("manage_level"), TEXT("get_summary"), TEXT("path-gate-level-count-summary-two")));
	TheirsTwo->GetOutermost()->SetDirtyFlag(false);
	Open->SetCurrentLevel(Previous);
	TestFalse(TEXT("Team A is answered with Team B's level current"), (CurrentOne + CurrentTwo).Contains(NotAnswered));
	TestFalse(TEXT("no actor count of Team B's current level"), CurrentOne.Contains(TEXT("\"actorCount\"")));
	TestFalse(TEXT("nor whether it is saved"), CurrentOne.Contains(TEXT("\"unsaved\"")));
	TestEqual(TEXT("the same for Team B's level of two actors, unsaved, but for its path"),
		CurrentTwo.Replace(*Fixture.PathOf(TheirsTwo), *Fixture.PathOf(TheirsOne)), CurrentOne);
	TestTrue(TEXT("the owner counts the current level's actors"), OwnerCurrent >= 1);

	StreamOut(TheirsTwo, Open, EntryTwo);
	StreamOut(TheirsOne, Open, EntryOne);
	TheirsOne->DestroyWorld(false);
	TheirsTwo->DestroyWorld(false);
	return true;
}
#endif
