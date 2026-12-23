// Copyright (c) 2025 EngineWire Contributors

#include "Replay/McpReplayProbe.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Engine/Level.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpReplayFidelityTest, "EngineWire.Cinematics.ReplayFidelity",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpReplayCallerTest, "EngineWire.Cinematics.ReplayCaller",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A level of its own package, never saved.
UWorld* RpLevel(const FString& PackageName)
{
	UPackage* Package = CreatePackage(*PackageName);
	return UWorld::CreateWorld(EWorldType::Editor, false, FName(*FPackageName::GetShortName(PackageName)), Package, true);
}

// Gives Level to World as the engine's streaming does: World owns it, and holds it in the collection that a world's actor
// iterators read.
void RpGive(ULevel& Level, UWorld& World)
{
	Level.OwningWorld->FindOrAddCollectionByType(ELevelCollectionType::DynamicSourceLevels).RemoveLevel(&Level);
	Level.OwningWorld = &World;
	World.FindOrAddCollectionByType(ELevelCollectionType::DynamicSourceLevels).AddLevel(&Level);
}

// An actor of the tracked class in Level at X.
AActor* RpActor(UWorld& Level, const TCHAR* Name, double X)
{
	FActorSpawnParameters Params;
	Params.Name = Name;
	return Level.SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform(FVector(X, 0.0, 0.0)), Params);
}

// A track falling 30 cm a sample for Count samples; the replay is the live path moved by Offset, or Frozen at the start.
McpReplay::FTrack RpTrack(const FString& Label, int32 Count, double Offset, bool bInReplay = true, bool bFrozen = false)
{
	McpReplay::FTrack Track;
	Track.Label = Label;
	Track.Class = TEXT("StaticMeshActor");
	Track.bReplicates = !bFrozen;
	Track.bReplicatesMovement = !bFrozen;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Track.Live.Add(FVector(0.0, 0.0, 1000.0 - 30.0 * Index));
		if (bInReplay)
		{
			Track.Replay.Add(bFrozen ? Track.Live[0] : Track.Live.Last() + FVector(Offset, 0.0, 0.0));
		}
	}
	return Track;
}

TMap<FString, int32> RpCounts(const TSharedPtr<FJsonObject>& Measured, const TCHAR* Field)
{
	TMap<FString, int32> Out;
	for (const TSharedPtr<FJsonValue>& Row : Measured->GetArrayField(Field))
	{
		Out.Add(Row->AsObject()->GetStringField(TEXT("check")), static_cast<int32>(Row->AsObject()->GetNumberField(TEXT("count"))));
	}
	return Out;
}
} // namespace

bool FMcpReplayFidelityTest::RunTest(const FString& Parameters)
{
	const McpReplay::FLimits Limits;
	const TSharedPtr<FJsonObject> Ok = McpReplay::Measure({RpTrack(TEXT("Crate"), 20, 2.0)}, nullptr, 0.1, Limits);
	TestEqual(TEXT("a faithful replay is ok"), Ok->GetStringField(TEXT("verdict")), FString(TEXT("ok")));

	McpReplay::FTrack Choppy = RpTrack(TEXT("Choppy"), 20, 0.0);
	for (int32 Index = 1; Index < Choppy.Replay.Num(); Index += 2)
	{
		Choppy.Replay[Index] = Choppy.Replay[Index - 1];  // the replay holds every other position
	}
	McpReplay::FTrack Spawned = RpTrack(TEXT("Grenade"), 20, 0.0, false);
	Spawned.bSpawned = true;
	Spawned.bReplicates = false;
	const TArray<McpReplay::FTrack> Tracks = {RpTrack(TEXT("Frozen"), 20, 0.0, true, true), RpTrack(TEXT("Drifted"), 20, 120.0), Spawned, Choppy};
	const TSharedPtr<FJsonObject> Bad = McpReplay::Measure(Tracks, nullptr, 0.1, Limits);
	const TMap<FString, int32> Problems = RpCounts(Bad, TEXT("problems"));
	TestEqual(TEXT("frozen_in_replay"), Problems.FindRef(TEXT("frozen_in_replay")), 1);
	TestEqual(TEXT("diverged"), Problems.FindRef(TEXT("diverged")), 1);
	TestEqual(TEXT("missing_in_replay"), Problems.FindRef(TEXT("missing_in_replay")), 1);
	TestEqual(TEXT("choppy is a note"), RpCounts(Bad, TEXT("notes")).FindRef(TEXT("choppy")), 1);
	TestEqual(TEXT("choppy is within tolerance"), Problems.Num(), 3);

	McpReplay::FTrack Lagging = RpTrack(TEXT("Lagging"), 20, 0.0);
	for (int32 Index = 0; Index < Lagging.Live.Num(); ++Index)
	{
		Lagging.Live[Index].Z = 3000.0 - 80.0 * Index;
		Lagging.Replay[Index] = Lagging.Live[FMath::Max(Index - 1, 0)];  // one sample late
	}
	TestEqual(TEXT("a late replay is diverged without slack"), RpCounts(McpReplay::Measure({Lagging}, nullptr, 0.1, Limits), TEXT("problems")).FindRef(TEXT("diverged")), 1);
	Lagging.SlackSeconds = 0.135;
	TestEqual(TEXT("and lag within its slack"), RpCounts(McpReplay::Measure({Lagging}, nullptr, 0.1, Limits), TEXT("problems")).Num(), 0);
	McpReplay::FTrack Rerun = RpTrack(TEXT("Rerun"), 20, 0.0);
	Rerun.bReplicatesMovement = false;
	TestEqual(TEXT("resimulated"), RpCounts(McpReplay::Measure({Rerun}, nullptr, 0.1, Limits), TEXT("notes")).FindRef(TEXT("resimulated")), 1);

	TArray<McpReplay::FTrack> Still = {RpTrack(TEXT("Rock"), 20, 0.0)};
	Still[0].Live.Init(FVector::ZeroVector, 20);
	Still[0].Replay.Init(FVector::ZeroVector, 20);
	TestEqual(TEXT("nothing_moved"), RpCounts(McpReplay::Measure(Still, nullptr, 0.1, Limits), TEXT("notes")).FindRef(TEXT("nothing_moved")), 1);

	McpReplay::FKillcam Killcam;
	Killcam.Killer = TEXT("Sniper");
	Killcam.Victim = TEXT("Runner");
	Killcam.Seconds = 3.0;
	Killcam.Recorded = 2.0;
	Killcam.bKillerFound = Killcam.bVictimFound = true;
	Killcam.VictimSeen = {true, false, false, false};
	const TMap<FString, int32> Kill = RpCounts(McpReplay::Measure({RpTrack(TEXT("Crate"), 20, 0.0)}, &Killcam, 0.1, Limits), TEXT("problems"));
	TestEqual(TEXT("killcam_victim_unseen"), Kill.FindRef(TEXT("killcam_victim_unseen")), 1);
	TestEqual(TEXT("killcam_window_short"), Kill.FindRef(TEXT("killcam_window_short")), 1);
	Killcam.bVictimFound = false;
	const TMap<FString, int32> Lost = RpCounts(McpReplay::Measure({RpTrack(TEXT("Crate"), 20, 0.0)}, &Killcam, 0.1, Limits), TEXT("problems"));
	TestEqual(TEXT("killcam_actor_missing"), Lost.FindRef(TEXT("killcam_actor_missing")), 1);
	TestEqual(TEXT("an unseen victim is not reported when it is missing"), Lost.FindRef(TEXT("killcam_victim_unseen")), 0);
	return true;
}

// verify_replay's ticker runs with no caller. A held caller's track is given no other team's actor: with one of the
// tracked class nearest in Team B's streamed level, Team A's track has no counterpart until Team A's own level holds one.
bool FMcpReplayCallerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Root = FString::Printf(TEXT("/Game/McpReplayCaller_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	UWorld* Ours = RpLevel(Root + TEXT("/TeamA/L_Own"));
	UWorld* Theirs = RpLevel(Root + TEXT("/TeamB/L_Streamed"));
	if (!TestTrue(TEXT("a level of each team's"), Ours && Theirs))
	{
		return false;
	}
	FMcpCapabilityPrincipal TeamA;
	TeamA.Identity = TEXT("scoped:teama");
	TeamA.Scopes = {EMcpCapabilityScope::Read, EMcpCapabilityScope::Write};
	TeamA.AllowedPathPrefixes = {Root + TEXT("/TeamA")};
	AActor* Near = RpActor(*Theirs, TEXT("RpTheirs"), 50.0);
	RpGive(*Theirs->PersistentLevel, *Ours);
	Ours->AddLevel(Theirs->PersistentLevel);

	McpReplay::FTrack Spawned;
	Spawned.Class = TEXT("StaticMeshActor");
	Spawned.bSpawned = true;
	McpReplay::FTrack Placed;
	Placed.Name = TEXT("RpTheirs");
	const auto Pick = [Ours](const McpReplay::FTrack& Track, const FMcpCapabilityPrincipal* Caller, const TArray<TWeakObjectPtr<AActor>>& Taken = {})
		{ return McpReplay::CounterpartOf(*Ours, Track, FVector::ZeroVector, Taken, Caller); };
	TestTrue(TEXT("the owner's track finds Team B's actor by class"), Near && Pick(Spawned, nullptr) == Near);
	TestTrue(TEXT("and by name"), Near && Pick(Placed, nullptr) == Near);
	TestNull(TEXT("Team A's track finds no actor of Team B's by class"), Pick(Spawned, &TeamA));
	TestNull(TEXT("nor by name"), Pick(Placed, &TeamA));
	AActor* Own = RpActor(*Ours, TEXT("RpOwn"), 150.0);
	TestTrue(TEXT("Team A's own actor is found, though Team B's is nearer"), Own && Pick(Spawned, &TeamA) == Own);
	TestTrue(TEXT("the owner's track still takes the nearest"), Pick(Spawned, nullptr) == Near);
	TestTrue(TEXT("or the next when that one is another track's"), Pick(Spawned, nullptr, {Near}) == Own);

	Ours->RemoveLevel(Theirs->PersistentLevel);
	RpGive(*Theirs->PersistentLevel, *Theirs);
	for (UWorld* Level : {Theirs, Ours})
	{
		Level->GetOutermost()->SetDirtyFlag(false);
		Level->DestroyWorld(false);
	}
	return true;
}
#endif
