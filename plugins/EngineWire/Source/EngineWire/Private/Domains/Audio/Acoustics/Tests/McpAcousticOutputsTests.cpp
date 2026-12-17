// Copyright (c) 2025 EngineWire Contributors

// What a compile writes: a volume's priority that truly outranks, outputs owned by the compile and map that made them,
// put back as they were when a later step fails, and a replacement that counts only the actors the editor destroyed.

#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Outputs/McpAudioOutputs.h"
#include "Dom/JsonObject.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Sound/ReverbEffect.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticPriorityTest, "EngineWire.Audio.AcousticPlace.Priority", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// One more where one more is more; the next float where one more rounds back (2^24); nothing past the last float.
bool FMcpAcousticPriorityTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    TestEqual(TEXT("one over 3"), McpAcousticPlace::NextPriority(3.0f).Get(0.0f), 4.0f);
    const float Wide = 16777216.0f;
    TestTrue(TEXT("over 2^24, strictly greater"), McpAcousticPlace::NextPriority(Wide).Get(0.0f) > Wide);
    TestFalse(TEXT("nothing over the last float"), McpAcousticPlace::NextPriority(TNumericLimits<float>::Max()).IsSet());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticLosingReverbTest, "EngineWire.Audio.AcousticPlace.LosingReverb", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A rerun is held back only by an indoor room it cannot read that an earlier volume plays a reverb over: not by one that
// never had a volume (a closet too small for a receiver), a room it reads, or an outdoors room.
bool FMcpAcousticLosingReverbTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpAcousticAnalysis::FResult Result;
    const auto AddRoom = [&Result](bool bFitted, bool bOutdoors, double X)
    {
        McpAcousticAnalysis::FRoomResult& Room = Result.Rooms.AddDefaulted_GetRef();
        Room.Index = Result.Rooms.Num() - 1;
        Room.bFitted = bFitted;
        Room.bOutdoors = bOutdoors;
        Room.Samples = {FVector(X, 0.0, 0.0), FVector(X + 50.0, 0.0, 0.0)};
    };
    AddRoom(true, false, 0.0);     // read, under an earlier volume
    AddRoom(false, false, 500.0);  // unread, never under one
    AddRoom(false, false, 60.0);   // unread, its first spot under an earlier volume
    AddRoom(false, true, 0.0);     // outdoors, under one
    const auto Covered = [](const FVector& At) { return At.X < 100.0; };
    const TArray<const McpAcousticAnalysis::FRoomResult*> Losing = McpAcousticPlace::LosingReverb(Result, Covered);
    TestEqual(TEXT("one room would lose its reverb"), Losing.Num(), 1);
    TestTrue(TEXT("the unread room an earlier volume covers"), Losing.Num() == 1 && Losing[0]->Index == 2);
    Result.Rooms.RemoveAt(2);
    TestEqual(TEXT("a room that never had a volume does not hold a rerun back"), McpAcousticPlace::LosingReverb(Result, Covered).Num(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticOutputsTest, "EngineWire.Audio.AcousticOutputs.Owned", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// An output another owner made is refused; its own owner takes it back, refused while it holds unsaved changes, and
// a failure after the write puts its values back.
bool FMcpAcousticOutputsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Folder = TEXT("/Temp/EngineWireTests/AcousticOutputs"), Name = TEXT("RE_Owned");
    FString Error, Code;
    McpAudioOutputs::FOutputs First(TEXT("test:a@/Temp/Map"));
    UReverbEffect* Made = First.Take<UReverbEffect>(Folder, Name, Error, Code);
    if (!TestNotNull(FString::Printf(TEXT("a new output is made (%s)"), *Error), Made))
    {
        return false;
    }
    Made->DecayTime = 2.0f;
    First.Keep();
    Made->GetOutermost()->SetDirtyFlag(true); // an edit nobody saved
    McpAudioOutputs::FOutputs Other(TEXT("test:b@/Temp/Map"));
    TestFalse(TEXT("another owner's output is refused"), Other.Check(Folder, Name, UReverbEffect::StaticClass(), Error, Code));
    TestEqual(TEXT("as ASSET_EXISTS"), Code, FString(TEXT("ASSET_EXISTS")));
    McpAudioOutputs::FOutputs Same(TEXT("test:a@/Temp/Map"));
    TestFalse(TEXT("its own output with unsaved changes is refused"), Same.Check(Folder, Name, UReverbEffect::StaticClass(), Error, Code));
    TestEqual(TEXT("as UNSAVED_CHANGES"), Code, FString(TEXT("UNSAVED_CHANGES")));
    Made->GetOutermost()->SetDirtyFlag(false);
    UReverbEffect* Again = Same.Take<UReverbEffect>(Folder, Name, Error, Code);
    TestTrue(TEXT("its own clean output is taken back"), Again == Made);
    if (Again)
    {
        Again->DecayTime = 9.0f;
        Same.Restore();
        TestEqual(TEXT("a failure after the write puts its value back"), Made->DecayTime, 2.0f);
        TestFalse(TEXT("and leaves it clean"), Made->GetOutermost()->IsDirty());
    }
    Made->ClearFlags(RF_Public | RF_Standalone);
    Made->MarkAsGarbage();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticOutputsMakerTest, "EngineWire.Audio.AcousticOutputs.MakerWithheld", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// An output in a caller's folder that a compile of another team's map made is refused without naming that map; a caller
// that may see the map is told who made it.
bool FMcpAcousticOutputsMakerTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    FMcpPathGateFixture Fixture;
    const FString Folder = Fixture.TeamA / TEXT("Audio"), Name = TEXT("RE_Theirs"), Secret = Fixture.TeamB / TEXT("Maps/Secret");
    FString Error, Code;
    McpAudioOutputs::FOutputs Theirs(TEXT("test:a@") + Secret);
    UReverbEffect* Made = Theirs.Take<UReverbEffect>(Folder, Name, Error, Code);
    if (!TestNotNull(FString::Printf(TEXT("an output made for a map of team B (%s)"), *Error), Made))
    {
        return false;
    }
    Theirs.Keep();
    const McpAudioOutputs::FOutputs Ours(TEXT("test:b@") + Fixture.TeamA / TEXT("Maps/Mine"));
    {
        const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.A);
        TestFalse(TEXT("team A's compile is refused it"), Ours.Check(Folder, Name, UReverbEffect::StaticClass(), Error, Code));
        TestEqual(TEXT("as ASSET_EXISTS"), Code, FString(TEXT("ASSET_EXISTS")));
        TestTrue(TEXT("without naming team B's map: ") + Error, !Error.Contains(Fixture.TeamB) && Error.Contains(TEXT("another compile made it")));
    }
    TestFalse(TEXT("a caller held to no paths is refused it too"), Ours.Check(Folder, Name, UReverbEffect::StaticClass(), Error, Code));
    TestTrue(TEXT("and told who made it: ") + Error, Error.Contains(Secret));
    Made->GetOutermost()->SetDirtyFlag(false);
    Made->ClearFlags(RF_Public | RF_Standalone);
    Made->MarkAsGarbage();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticOutputsUnsavedMapTest, "EngineWire.Audio.AcousticOutputs.UnsavedMap", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A map not saved yet owns its outputs for this editor run: a rerun in it keeps them, and a new map that a later run gives
// the same /Temp name is refused them (told an earlier run made them), never handed them; a saved map's owner is its name.
bool FMcpAcousticOutputsUnsavedMapTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Map = FString::Printf(TEXT("/Temp/Untitled_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
    UPackage* Unsaved = CreatePackage(*Map);
    const FString Mine = McpAudioOutputs::OwnerOf(TEXT("test:a"), *Unsaved);
    TestTrue(TEXT("an unsaved map's owner names this run: ") + Mine, Mine.StartsWith(TEXT("test:a@") + Map + TEXT("#")) && Mine.Len() > Map.Len() + 8);
    TestEqual(TEXT("the same in a rerun"), McpAudioOutputs::OwnerOf(TEXT("test:a"), *Unsaved), Mine);
    TestEqual(TEXT("a saved map's is its name"), McpAudioOutputs::OwnerOf(TEXT("test:a"), *GetTransientPackage()), FString(TEXT("test:a@/Engine/Transient")));
    const FString Folder = TEXT("/Temp/EngineWireTests/AcousticOutputs"), Name = TEXT("RE_Unsaved_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    FString Error, Code;
    McpAudioOutputs::FOutputs Earlier(TEXT("test:a@") + Map + TEXT("#") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
    UReverbEffect* Made = Earlier.Take<UReverbEffect>(Folder, Name, Error, Code);
    if (!TestNotNull(FString::Printf(TEXT("an output an earlier run made for a map of that name (%s)"), *Error), Made))
    {
        return false;
    }
    Earlier.Keep();
    Made->GetOutermost()->SetDirtyFlag(false);
    TestFalse(TEXT("this run's map is refused it"), McpAudioOutputs::FOutputs(Mine).Check(Folder, Name, UReverbEffect::StaticClass(), Error, Code));
    TestTrue(TEXT("as ASSET_EXISTS, saying an earlier run made it: ") + Error, Code == TEXT("ASSET_EXISTS") && Error.Contains(TEXT("earlier editor run")));
    Made->ClearFlags(RF_Public | RF_Standalone);
    Made->MarkAsGarbage();
    Unsaved->MarkAsGarbage();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticReplacementTest, "EngineWire.Audio.AcousticPlace.Replacement", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// In a world of its own, never the editor's: an earlier actor the editor will not destroy (a world's settings never
// are) is named in notRemoved and not counted as removed; a placed one it will not destroy is named when a refusal
// discards the replacement, and a discard that destroys every placed one says the level was not changed.
bool FMcpAcousticReplacementTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("ReplacementTest")), nullptr, true);
    if (!TestNotNull(TEXT("a world of its own"), World) || !TestNotNull(TEXT("with its settings"), World->GetWorldSettings()))
    {
        return false;
    }
    World->GetOutermost()->SetFlags(RF_Transient);
    const auto NewActor = [World]()
    {
        FActorSpawnParameters Params;
        Params.ObjectFlags = RF_Transient;
        return World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
    };
    AActor* Settings = World->GetWorldSettings();
    const TSharedPtr<FJsonObject> Resp = MakeShared<FJsonObject>();
    {
        McpAcousticPlace::FReplacement Replacement(World, {NewActor(), Settings});
        Replacement.Add(NewActor());
        Replacement.Commit(Resp);
    }
    TestEqual(TEXT("only the earlier actor the editor destroyed counts as removed"), int32(Resp->GetNumberField(TEXT("removed"))), 1);
    const TArray<TSharedPtr<FJsonValue>> Kept = Resp->GetArrayField(TEXT("notRemoved"));
    TestTrue(TEXT("the one it kept is named"), Kept.Num() == 1 && Kept[0]->AsString() == Settings->GetActorLabel());
    McpAcousticPlace::FReplacement Refused(World, {});
    Refused.Add(Settings);
    TestTrue(TEXT("a placed actor the editor kept is named when the replacement is discarded"), Refused.Discard(TEXT("volumes")).Contains(Settings->GetActorLabel()));
    McpAcousticPlace::FReplacement Clean(World, {});
    AActor* Placed = NewActor();
    Clean.Add(Placed);
    TestEqual(TEXT("a discard that destroys every placed actor leaves the level as it was"), Clean.Discard(TEXT("volumes")), FString(TEXT(" The level's volumes were not changed.")));
    TestTrue(TEXT("and the placed actor is gone"), !IsValid(Placed) || Placed->IsActorBeingDestroyed());
    World->DestroyWorld(false);
    return true;
}
#endif
