#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateSkyLightTest, "EngineWire.PathGate.SkyLight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateSkyLight
{
// build_environment ensure_single_sky_light as Caller (null: the owner), through the in-process dispatch entry, its
// reply captured.
FMcpCapturedResponse Ensure(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const TCHAR* Id)
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("action"), TEXT("ensure_single_sky_light"));
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&Bridge, Id, &Body]() { Bridge.RunHandlerInProcess(Id, TEXT("build_environment"), Body, nullptr); }, false);
}

// The reply whole: its code, message and every field, as one string to compare.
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

// The sky lights of the level open in the editor, whoever's level holds each.
TArray<AActor*> SkyLightsInLevel()
{
	return McpHandlerUtils::GetAllLevelActorsUnheld().FilterByPredicate([](const AActor* Actor) { return Actor && Actor->IsA<ASkyLight>(); });
}

// The open level's own sky lights (the level a new project starts in has one), left out of the editor's actor list, as
// a transient actor is, until this goes.
struct FSetAside
{
	const TArray<AActor*> Lights = SkyLightsInLevel();
	FSetAside() { for (AActor* Light : Lights) Light->SetFlags(RF_Transient); }
	~FSetAside() { for (AActor* Light : Lights) Light->ClearFlags(RF_Transient); }
};

// A level of Folder's team, never saved, holding one sky light labelled Label.
UWorld* LevelWithSkyLight(FMcpPathGateFixture& Fixture, const FString& Folder, const TCHAR* Name, const TCHAR* Label)
{
	UPackage* Package = McpCreatePackageOrNull(Folder + TEXT("/") + Name);
	UWorld* World = Package ? UWorld::CreateWorld(EWorldType::Editor, false, FName(Name), Package, true) : nullptr;
	if (!World)
	{
		return nullptr;
	}
	Fixture.Packages.Add(Package);
	FActorSpawnParameters Params;
	Params.Name = MakeUniqueObjectName(World->PersistentLevel, ASkyLight::StaticClass(), FName(Label));
	ASkyLight* Sky = World->SpawnActor<ASkyLight>(ASkyLight::StaticClass(), FTransform::Identity, Params);
	if (Sky)
	{
		Sky->SetActorLabel(Label);
	}
	Package->SetDirtyFlag(false);
	return Sky ? World : nullptr;
}

// Level streamed into Open, as a sublevel is (its actors' world is Open's, their level and package their own), or not.
void Stream(UWorld* Level, UWorld* Open, bool bIn)
{
	Level->PersistentLevel->OwningWorld = bIn ? Open : Level;
	bIn ? Open->AddLevel(Level->PersistentLevel) : Open->RemoveLevel(Level->PersistentLevel);
}
} // namespace McpPathGateSkyLight

// A caller held to the open level's folder and Team A's, whose own levels streamed into the open level hold its sky
// lights, while Team B's levels streamed in beside them hold 0, 1 or 2 more. Team A is told of, counts and keeps only
// its own: its reply is the same whatever Team B's levels hold, names nothing of them, and nothing is written to them or
// spawned beside them. The owner still counts every sky light in the level.
bool FMcpPathGateSkyLightTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateSkyLight;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	UWorld* Open = McpHandlerUtils::GetEditorWorldUnheld();
	if (!Bridge || !Open || McpHandlerUtils::IsPlaySessionRunning())
	{
		AddError(TEXT("No editor subsystem or editor level, or Play runs; the sky light check cannot be proven here."));
		return false;
	}
	const FSetAside Aside;
	if (!TestEqual(TEXT("the open level's own sky lights are set aside"), SkyLightsInLevel().Num(), 0))
	{
		return false;
	}
	FMcpPathGateFixture Fixture;
	FMcpCapabilityPrincipal Own = Fixture.A;
	Own.AllowedPathPrefixes = {Open->GetOutermost()->GetName(), Fixture.TeamA}; // the open map alone, not its folder
	UWorld* Ours = LevelWithSkyLight(Fixture, Fixture.TeamA, TEXT("L_SkyOurs"), TEXT("SkyLight"));
	UWorld* OursExtra = LevelWithSkyLight(Fixture, Fixture.TeamA, TEXT("L_SkyOursExtra"), TEXT("Sky_OursExtra"));
	UWorld* TheirsOne = LevelWithSkyLight(Fixture, Fixture.TeamB, TEXT("L_SkyTheirsOne"), TEXT("Sky_TheirsOne"));
	UWorld* TheirsTwo = LevelWithSkyLight(Fixture, Fixture.TeamB, TEXT("L_SkyTheirsTwo"), TEXT("Sky_TheirsTwo"));
	const TArray<UWorld*> Levels = {Ours, OursExtra, TheirsOne, TheirsTwo};
	if (!TestFalse(TEXT("a level of each team's with a sky light"), Levels.Contains(nullptr)))
	{
		for (UWorld* Level : Levels)
		{
			if (Level) Level->DestroyWorld(false);
		}
		return false;
	}
	const auto NamesTheirs = [](const FString& Text) { return Text.Contains(TEXT("Sky_Theirs")) || Text.Contains(TEXT("TeamB")); };

	// Two sky lights of Team A's own: the call refuses to pick for it, the same whatever Team B's levels hold.
	Stream(Ours, Open, true);
	Stream(OursExtra, Open, true);
	const FMcpCapturedResponse Two = Ensure(*Bridge, &Own, TEXT("path-gate-sky-two"));
	Stream(TheirsOne, Open, true);
	const FMcpCapturedResponse TwoAndOne = Ensure(*Bridge, &Own, TEXT("path-gate-sky-two-one"));
	Stream(TheirsTwo, Open, true);
	const FMcpCapturedResponse TwoAndTwo = Ensure(*Bridge, &Own, TEXT("path-gate-sky-two-two"));
	TestEqual(TEXT("Team A is told of its own two sky lights"), Two.ErrorCode, FString(TEXT("MULTIPLE_SKY_LIGHTS")));
	TestTrue(TEXT("counted as two"), Two.Message.Contains(TEXT("has 2 sky lights")));
	TestEqual(TEXT("the same with one of Team B's beside them"), Whole(TwoAndOne), Whole(Two));
	TestEqual(TEXT("and with two"), Whole(TwoAndTwo), Whole(Two));
	TestFalse(TEXT("naming nothing of Team B's"), NamesTheirs(Whole(TwoAndTwo)));

	// One of its own: kept as it is, the same whether Team B's levels hold two sky lights or none.
	Stream(OursExtra, Open, false);
	const FMcpCapturedResponse OneBesideTwo = Ensure(*Bridge, &Own, TEXT("path-gate-sky-one-two"));
	const FMcpCapturedResponse Owner = Ensure(*Bridge, nullptr, TEXT("path-gate-sky-owner"));
	Stream(TheirsOne, Open, false);
	Stream(TheirsTwo, Open, false);
	const FMcpCapturedResponse OneAlone = Ensure(*Bridge, &Own, TEXT("path-gate-sky-one"));
	TestTrue(TEXT("Team A's one sky light is kept"), OneAlone.bCaptured && OneAlone.bSuccess);
	TestTrue(TEXT("as it was, nothing spawned or relabelled"), OneAlone.Result.IsValid() &&
		!OneAlone.Result->GetBoolField(TEXT("spawned")) && !OneAlone.Result->GetBoolField(TEXT("relabelled")));
	TestEqual(TEXT("the same with two of Team B's beside it"), Whole(OneBesideTwo), Whole(OneAlone));
	TestFalse(TEXT("naming nothing of Team B's"), NamesTheirs(Whole(OneBesideTwo)));
	TestEqual(TEXT("the owner counts every sky light in the level"), Owner.ErrorCode, FString(TEXT("MULTIPLE_SKY_LIGHTS")));
	TestTrue(TEXT("all three"), Owner.Message.Contains(TEXT("has 3 sky lights")));

	TestFalse(TEXT("Team B's levels are left unchanged"), TheirsOne->GetOutermost()->IsDirty() || TheirsTwo->GetOutermost()->IsDirty());
	TestEqual(TEXT("and no sky light was spawned"), SkyLightsInLevel().Num(), 1);
	Stream(Ours, Open, false);

	// None of its own while Team B's level is the current one: Team A is given one in the open map, which is its own.
	ULevel* const Previous = Open->GetCurrentLevel();
	const bool bWasDirty = Open->GetOutermost()->IsDirty();
	Stream(TheirsOne, Open, true);
	Open->SetCurrentLevel(TheirsOne->PersistentLevel);
	const FMcpCapturedResponse Given = Ensure(*Bridge, &Own, TEXT("path-gate-sky-given"));
	Open->SetCurrentLevel(Previous);
	Stream(TheirsOne, Open, false);
	const TArray<AActor*> Spawned = SkyLightsInLevel();
	TestTrue(TEXT("with none of its own Team A is given one"), Given.bSuccess && Given.Result.IsValid() && Given.Result->GetBoolField(TEXT("spawned")));
	TestTrue(TEXT("in the open map, not in Team B's current level"), Spawned.Num() == 1 && Spawned[0]->GetLevel() == Open->PersistentLevel);
	TestFalse(TEXT("which is left unchanged"), TheirsOne->GetOutermost()->IsDirty());
	for (AActor* Sky : Spawned)
	{
		Open->EditorDestroyActor(Sky, false);
	}
	Open->GetOutermost()->SetDirtyFlag(bWasDirty);
	for (UWorld* Level : Levels)
	{
		Level->DestroyWorld(false);
	}
	return true;
}
#endif
