#include "Core/Security/McpReplyJudge.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "Core/Security/McpReplyScope.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Domains/Log/McpLogReaders.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateActorNamesTest, "EngineWire.PathGate.ActorNames",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateActorNames
{
// A level of Folder's team in a package there, never saved. Informed gives it an editor world context of its own, as the
// level open in the editor has; the world a held caller is given is found there.
UWorld* MakeLevel(FMcpPathGateFixture& Fixture, const FString& Folder, const TCHAR* Name, bool bInformed)
{
	UPackage* Package = McpCreatePackageOrNull(Folder + TEXT("/") + Name);
	if (!Package)
	{
		return nullptr;
	}
	Fixture.Packages.Add(Package);
	Package->SetFlags(RF_Transient);
	UWorld* World = UWorld::CreateWorld(EWorldType::Editor, bInformed, FName(Name), Package, true);
	if (World && bInformed)
	{
		GEngine->CreateNewWorldContext(EWorldType::Editor).SetCurrentWorld(World);
	}
	return World;
}

AActor* Place(UWorld& World, const FString& Label)
{
	FActorSpawnParameters Params;
	Params.ObjectFlags = RF_Transient;
	AActor* Actor = World.SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform::Identity, Params);
	if (Actor && !Label.IsEmpty())
	{
		Actor->SetActorLabel(Label);
	}
	return Actor;
}

// The judge alone, as a thread with no request of its own runs it (an active request scope is the game thread's).
FString JudgedHere(const FMcpCapabilityPrincipal& Caller, const TSet<FString>& Named, const FString& Text, uint8& Reach)
{
	McpReplyJudge::FJudge Judge(Caller, Named);
	int32 Replaced = 0;
	Reach = McpReplyJudge::ReachNone;
	return Judge.Text(Text, Reach, Replaced);
}

FString Judged(const FMcpCapabilityPrincipal& Caller, const TSet<FString>& Named, const FString& Text, uint8& Reach)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(&Caller);
	return JudgedHere(Caller, Named, Text, Reach);
}
} // namespace McpPathGateActorNames

// Team B's level streamed into Team A's: the names its actors go by leave Team A's replies and log lines. A label of one
// word, of several, a reply that is the label alone and a listing's label field become the placeholder; a label an actor
// of Team A's level shares, the engine's own label of an engine class, and a label Team A's request said itself stay.
// Off the game thread the last read stands. Team B is not given Team A's level, so nothing is withheld from it there.
bool FMcpPathGateActorNamesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateActorNames;
	FMcpPathGateFixture Fixture;
	const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(12);
	UWorld* Ours = MakeLevel(Fixture, Fixture.TeamA, TEXT("L_NamesOurs"), true);
	UWorld* Theirs = MakeLevel(Fixture, Fixture.TeamB, TEXT("L_NamesTheirs"), false);
	if (!TestTrue(TEXT("a level of each team's"), GEngine && Ours && Theirs && Ours->PersistentLevel && Theirs->PersistentLevel))
	{
		return false;
	}
	const FString Door = TEXT("VaultDoor_") + Id;
	const FString Vault = TEXT("Secret Vault ") + Id;
	const FString Lamp = TEXT("SharedLamp_") + Id;
	const FString Crate = TEXT("OurCrate_") + Id;
	Place(*Theirs, Door);
	Place(*Theirs, Vault);
	Place(*Theirs, Lamp);
	const AActor* Plain = Place(*Theirs, FString());
	Place(*Ours, Lamp);
	Place(*Ours, Crate);
	Ours->AddLevel(Theirs->PersistentLevel);
	const FString Hidden = McpReplyScope::Placeholder;
	const TSet<FString> None;
	uint8 Reach = 0;
	const FString Opened = Judged(Fixture.A, None, TEXT("opened ") + Door + TEXT(" by the gate"), Reach);
	TestEqual(TEXT("a one-word label of Team B's leaves Team A's reply"), Opened, TEXT("opened ") + Hidden + TEXT(" by the gate"));
	TestTrue(TEXT("as content outside its paths"), (Reach & McpReplyJudge::ReachOutside) != 0);
	TestEqual(TEXT("a reply that is the label alone goes whole"), Judged(Fixture.A, None, Door, Reach), Hidden);
	TestEqual(TEXT("so does one of several words"), Judged(Fixture.A, None, TEXT("lit ") + Vault + TEXT(" twice"), Reach),
		TEXT("lit ") + Hidden + TEXT(" twice"));
	const FString Own = Lamp + TEXT(" and ") + Crate + TEXT(" beside ") + (Plain ? Plain->GetActorLabel() : FString());
	TestEqual(TEXT("a shared label, Team A's own and an engine label stay"), Judged(Fixture.A, None, Own, Reach), Own);
	TestTrue(TEXT("and reach nothing outside"), (Reach & McpReplyJudge::ReachOutside) == 0);
	TestEqual(TEXT("a label the request said is said back"), Judged(Fixture.A, TSet<FString>{Door}, Door, Reach), Door);
	TestEqual(TEXT("Team B is told its own names"), Judged(Fixture.B, None, Door, Reach), Door);
	FString OffThread;
	Async(EAsyncExecution::Thread, [&]() { uint8 Ignored = 0; OffThread = JudgedHere(Fixture.A, None, Door, Ignored); }).Wait();
	TestEqual(TEXT("off the game thread the last read stands"), OffThread, Hidden);
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		TestFalse(TEXT("a log line naming the label is not shown to Team A"), McpLogReaders::MayShow(Fixture.A, TEXT("closing ") + Door));
		TestTrue(TEXT("one naming its own is"), McpLogReaders::MayShow(Fixture.A, TEXT("closing ") + Crate));
	}
	const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
	Entry->SetStringField(TEXT("label"), Door);
	Entry->SetStringField(TEXT("class"), TEXT("StaticMeshActor"));
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetArrayField(TEXT("actors"), {MakeShared<FJsonValueObject>(Entry)});
	Result->SetNumberField(TEXT("count"), 1);
	FString Message = TEXT("1 actor");
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		TestTrue(TEXT("a listing naming the label is confined"), McpReplyScope::Confine(Fixture.A, TEXT("actor-names-list"), Message, Result));
	}
	// A list entry that names content outside the caller's paths goes whole, as one naming a path does, so nothing else
	// said of that actor (its class, its place) goes either; the count beside the list is set to what is left.
	const TArray<TSharedPtr<FJsonValue>>* Listed = nullptr;
	TestTrue(TEXT("the entry with that label is left out whole"), Result->TryGetArrayField(TEXT("actors"), Listed) && Listed->IsEmpty());
	TestEqual(TEXT("and the count says what is left"), Result->GetIntegerField(TEXT("count")), 0);
	Ours->RemoveLevel(Theirs->PersistentLevel);
	GEngine->DestroyWorldContext(Ours);
	Ours->DestroyWorld(false);
	Theirs->DestroyWorld(false);
	return true;
}
#endif
