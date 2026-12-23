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
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateOrdinaryNamesTest, "EngineWire.PathGate.OrdinaryNames",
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

TSharedPtr<FJsonValue> Row(const TCHAR* Name, const TCHAR* Class)
{
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("name"), Name);
	Out->SetStringField(TEXT("class"), Class);
	return MakeShared<FJsonValueObject>(Out);
}

TSharedPtr<FJsonObject> Holding(const TCHAR* Key, const TCHAR* Text)
{
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(Key, Text);
	return Out;
}

// The strings of List, an object's name for an object.
FString Said(const TSharedPtr<FJsonObject>& In, const TCHAR* List)
{
	TArray<FString> Out;
	const TArray<TSharedPtr<FJsonValue>>* Each = nullptr;
	if (In->TryGetArrayField(List, Each))
	{
		for (const TSharedPtr<FJsonValue>& One : *Each)
		{
			Out.Add(One->Type == EJson::Object ? One->AsObject()->GetStringField(TEXT("name")) : One->AsString());
		}
	}
	return FString::Join(Out, TEXT("; "));
}
} // namespace McpPathGateActorNames

// Team B's level streamed into Team A's: the names its actors go by leave Team A's replies and log lines. A label of one
// word, of several, a reply that is the label alone and a listing's label field become the placeholder; a label an actor
// of Team A's level shares, a name the engine itself gave an engine class's actor (its class and a number, no more), and a
// label Team A's request said itself stay.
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
	const FString Private = TEXT("StaticMeshActor_PrivateDoor_") + Id;
	const FString Saved = TEXT("StaticMeshActor_UAID_F02F7480C9E3B40802_1234567890");
	Place(*Theirs, Private);
	Place(*Theirs, Saved);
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
	TestEqual(TEXT("a label Team B gave stays out though it starts as the engine's own do"), Judged(Fixture.A, None, Private, Reach), Hidden);
	TestEqual(TEXT("the name the engine gives an actor saved in a file of its own is none"), Judged(Fixture.A, None, Saved, Reach), Saved);
	TestEqual(TEXT("a label the request said is said back"), Judged(Fixture.A, TSet<FString>{Door}, Door, Reach), Door);
	TestEqual(TEXT("Team B is told its own names"), Judged(Fixture.B, None, Door, Reach), Door);
	{
		// A script that says the label only after a long comment is still told its own words.
		FString Script = TEXT("--");
		for (int32 Word = 0; Word < 3000; ++Word)
		{
			Script += FString::Printf(TEXT(" w%d"), Word);
		}
		const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetStringField(TEXT("script"), Script + TEXT("\n(return \"") + Door + TEXT("\")"));
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		McpReplyScope::Remember(TEXT("actor-names-long"), Payload);
		TSharedPtr<FJsonObject> Returned = MakeShared<FJsonObject>();
		Returned->SetStringField(TEXT("result"), Door);
		FString Ran = TEXT("ran");
		McpReplyScope::Confine(Fixture.A, TEXT("actor-names-long"), Ran, Returned);
		McpReplyScope::Forget(TEXT("actor-names-long"));
		TestEqual(TEXT("a word said after three thousand others is said back"), Returned->GetStringField(TEXT("result")), Door);
	}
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

// Team B labels actors with ordinary words, as the editor labels a placed mesh (Cube). In Team A's reply the same words are
// a field, a component of its own Blueprint and part of a warning about its own actor: all of it stays. Only where a field
// says an actor is such a word Team B's actor: a row with its class goes, an actorName is replaced, and so is what an
// actor is mounted on, attached to or hidden by, but not a component's parent or an audit's subject. A label with a
// capital inside is a name in running text as well, spelled so: the field keyLight is not the actor KeyLight.
bool FMcpPathGateOrdinaryNamesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateActorNames;
	FMcpPathGateFixture Fixture;
	const FString Crate = TEXT("OurCrate_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(12);
	UWorld* Ours = MakeLevel(Fixture, Fixture.TeamA, TEXT("L_WordsOurs"), true);
	UWorld* Theirs = MakeLevel(Fixture, Fixture.TeamB, TEXT("L_WordsTheirs"), false);
	if (!TestTrue(TEXT("a level of each team's"), GEngine && Ours && Theirs && Ours->PersistentLevel && Theirs->PersistentLevel))
	{
		return false;
	}
	for (const TCHAR* Label : {TEXT("Camera"), TEXT("Cube"), TEXT("KeyLight")})
	{
		Place(*Theirs, Label);
	}
	Place(*Ours, Crate);
	Ours->AddLevel(Theirs->PersistentLevel);
	const FString Hidden = McpReplyScope::Placeholder;
	const FString Warning = TEXT("Cube has no collision, so ") + Crate + TEXT(" falls through it");

	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	const TSharedPtr<FJsonObject> Camera = MakeShared<FJsonObject>();
	Camera->SetNumberField(TEXT("fov"), 90);
	Result->SetObjectField(TEXT("camera"), Camera);
	Result->SetStringField(TEXT("keyLight"), TEXT("on"));
	Result->SetStringField(TEXT("mode"), TEXT("Camera"));
	Result->SetArrayField(TEXT("warnings"), {MakeShared<FJsonValueString>(Warning), MakeShared<FJsonValueString>(TEXT("KeyLight casts no shadow"))});
	Result->SetArrayField(TEXT("components"), {Row(TEXT("Cube"), TEXT("StaticMeshComponent")), Row(TEXT("Camera"), TEXT("CameraComponent"))});
	Result->SetArrayField(TEXT("inView"), {Row(TEXT("Cube"), TEXT("/Script/Engine.StaticMeshActor")), Row(*Crate, TEXT("StaticMeshActor"))});
	Result->SetArrayField(TEXT("actors"), {MakeShared<FJsonValueString>(TEXT("Cube")), MakeShared<FJsonValueString>(Crate)});
	Result->SetStringField(TEXT("actorName"), TEXT("Camera"));
	Result->SetArrayField(TEXT("hiddenBy"), {MakeShared<FJsonValueObject>(Holding(TEXT("name"), TEXT("Cube"))), MakeShared<FJsonValueObject>(Holding(TEXT("name"), *Crate))});
	Result->SetStringField(TEXT("mountedOn"), TEXT("Cube"));
	Result->SetStringField(TEXT("attachedTo"), TEXT("Cube"));
	Result->SetObjectField(TEXT("composition"), Holding(TEXT("subject"), TEXT("Cube")));
	Result->SetObjectField(TEXT("finding"), Holding(TEXT("subject"), TEXT("Cube")));
	Result->SetObjectField(TEXT("component"), Holding(TEXT("parent"), TEXT("Cube")));
	FString Message = TEXT("Camera moved");
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		TestTrue(TEXT("a reply that says Team B's actors is confined"), McpReplyScope::Confine(Fixture.A, TEXT("ordinary-names"), Message, Result));
	}
	TestEqual(TEXT("the word in the message stays"), Message, FString(TEXT("Camera moved")));
	TestTrue(TEXT("a field keyed by the word stays"), Result->HasTypedField<EJson::Object>(TEXT("camera")));
	TestTrue(TEXT("so does one that differs from a label by its case"), Result->HasField(TEXT("keyLight")));
	TestEqual(TEXT("and the word as a setting's value"), Result->GetStringField(TEXT("mode")), FString(TEXT("Camera")));
	TestEqual(TEXT("components named with the words stay"), Said(Result, TEXT("components")), FString(TEXT("Cube; Camera")));
	TestTrue(TEXT("a warning with the word in it stays, one naming KeyLight goes"),
		Said(Result, TEXT("warnings")).StartsWith(Warning) && !Said(Result, TEXT("warnings")).Contains(TEXT("KeyLight")));
	TestEqual(TEXT("a row with the class of Team B's actor goes"), Said(Result, TEXT("inView")), Crate);
	TestEqual(TEXT("so does its name in a list of actors"), Said(Result, TEXT("actors")), Crate);
	TestEqual(TEXT("so does one of what hides an actor"), Said(Result, TEXT("hiddenBy")), Crate);
	TestEqual(TEXT("and an actorName is replaced"), Result->GetStringField(TEXT("actorName")), Hidden);
	TestEqual(TEXT("as is what an actor is mounted on"), Result->GetStringField(TEXT("mountedOn")), Hidden);
	TestEqual(TEXT("and what the actor a reply is about is attached to"), Result->GetStringField(TEXT("attachedTo")), Hidden);
	TestEqual(TEXT("and the actor a view is composed round"), Result->GetObjectField(TEXT("composition"))->GetStringField(TEXT("subject")), Hidden);
	TestEqual(TEXT("an audit's subject stays"), Result->GetObjectField(TEXT("finding"))->GetStringField(TEXT("subject")), FString(TEXT("Cube")));
	TestEqual(TEXT("and a component's parent"), Result->GetObjectField(TEXT("component"))->GetStringField(TEXT("parent")), FString(TEXT("Cube")));
	Ours->RemoveLevel(Theirs->PersistentLevel);
	GEngine->DestroyWorldContext(Ours);
	Ours->DestroyWorld(false);
	Theirs->DestroyWorld(false);
	return true;
}
#endif
