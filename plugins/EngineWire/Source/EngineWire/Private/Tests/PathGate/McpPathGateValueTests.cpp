#include "Core/Security/McpResolvedPaths.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonValue.h"
#include "Foundation/BridgeHelpers/Security/McpContentReference.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#include "UObject/ObjectRedirector.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateContentReferenceTest, "EngineWire.PathGate.ContentReference",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// One string read as content the way handlers read it: export text unwrapped, the paths a type spec, a list or a
// command holds, and no path where there is none.
bool FMcpPathGateContentReferenceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpContentReference;
	const auto Only = [](const TArray<FString>& Paths, const TCHAR* Path) { return Paths.Num() == 1 && Paths[0] == Path; };
	TestEqual(TEXT("export text names the path inside its quotes"), UnwrapExportText(TEXT("StaticMesh'/Game/B/SM.SM'")), FString(TEXT("/Game/B/SM.SM")));
	TestEqual(TEXT("a class path before the quotes too"), UnwrapExportText(TEXT(" /Script/Engine.StaticMesh\"/Game/B/SM\" ")), FString(TEXT("/Game/B/SM")));
	TestEqual(TEXT("prose with quotes is left as it is"), UnwrapExportText(TEXT("say 'hello'")), FString(TEXT("say 'hello'")));
	TestTrue(TEXT("a type spec's path"), Only(EmbeddedRootedPaths(TEXT("Object:/Game/B/BP_X")), TEXT("/Game/B/BP_X")));
	TestTrue(TEXT("a map spec's value type"), Only(EmbeddedRootedPaths(TEXT("Map<Name,Object:/Game/B/S_Row>")), TEXT("/Game/B/S_Row")));
	TestTrue(TEXT("a sub-object is cut"), Only(EmbeddedRootedPaths(TEXT("/Game/B/A.A:Sub")), TEXT("/Game/B/A.A")));
	TestTrue(TEXT("a command's path"), Only(EmbeddedRootedPaths(TEXT("open /Game/B/Maps/L_B")), TEXT("/Game/B/Maps/L_B")));
	TestEqual(TEXT("a list's paths"), EmbeddedRootedPaths(TEXT("/Game/A/X, /Game/B/Y")).Num(), 2);
	TestEqual(TEXT("no URL, share or native type"), EmbeddedRootedPaths(TEXT("https://x.y/Game/B //host/Game /Script/Engine.Actor")).Num(), 0);
	TestEqual(TEXT("list pieces"), ListPieces(TEXT(" a, b;c|d\ne ")).Num(), 5);
	TestTrue(TEXT("one path is one path"), IsOnePath(TEXT("/Game/B/Maps/L_B.L_B:PersistentLevel.Rock_1")));
	TestFalse(TEXT("a list is not"), IsOnePath(TEXT("/Game/A/X,/Game/A/Y")) || IsOnePath(TEXT("/Game/A/X /Game/A/Y")));
	TestTrue(TEXT("a relative path is path-shaped"), IsPathShaped(TEXT("TeamB/SM_Rock")));
	TestFalse(TEXT("prose is not"), IsPathShaped(TEXT("image of a rock")));
	TestTrue(TEXT("/Game is a fixed root"), IsUnderFixedRoot(TEXT("/Game/B/X")));
	TestFalse(TEXT("/GameX is not"), IsUnderFixedRoot(TEXT("/GameX/B")));
	TestFalse(TEXT("nor is a number after a slash"), IsUnderFixedRoot(TEXT("/2")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGatePrequeueScanTest, "EngineWire.PathGate.PrequeueScan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The socket-thread gate holds a path to the prefixes whatever key carries it: export text, a type spec, a JSON key.
// A path written inside a value is checked but proves no target; prose with a slash in it is no path.
bool FMcpPathGatePrequeueScanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpCapabilityAuthorization;
	FMcpCapabilityPrincipal TeamA;
	TeamA.Scopes = {EMcpCapabilityScope::Write};
	TeamA.AllowedPathPrefixes = {TEXT("/Game/TeamA")};
	const auto Scan = [](const FString& Key, const FString& Value)
	{
		TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetStringField(Key, Value);
		return CollectPayloadPaths(Payload, true);
	};
	const FMcpPayloadPathScan Export = Scan(TEXT("meshPath"), TEXT("StaticMesh'/Game/TeamB/SM_B.SM_B'"));
	TestTrue(TEXT("export text is its path, a target"), Export.Paths.Contains(TEXT("/Game/TeamB/SM_B.SM_B")) && Export.Targets == 1);
	TestFalse(TEXT("and refused"), CheckPaths(TeamA, Export.Paths).bAllowed);
	const FMcpPayloadPathScan Spec = Scan(TEXT("variableType"), TEXT("Object:/Game/TeamB/BP_B"));
	TestTrue(TEXT("a type spec's path is read, not a target"), Spec.Paths.Contains(TEXT("/Game/TeamB/BP_B")) && Spec.Targets == 0);
	TestFalse(TEXT("and refused"), CheckPaths(TeamA, Spec.Paths).bAllowed);
	TestTrue(TEXT("a path inside a list under any key"), Scan(TEXT("assets"), TEXT("/Game/TeamA/X, /Game/TeamB/Y")).Paths.Contains(TEXT("/Game/TeamB/Y")));
	const FMcpPayloadPathScan List = Scan(TEXT("assets"), TEXT("/Game/TeamA/X, /Game/TeamA/Y"));
	TestTrue(TEXT("a list of the caller's own paths is checked"), List.Paths.Contains(TEXT("/Game/TeamA/Y")) && CheckPaths(TeamA, List.Paths).bAllowed);
	TestEqual(TEXT("but is no target"), List.Targets, 0);
	TestEqual(TEXT("one path is"), Scan(TEXT("assets"), TEXT("/Game/TeamA/X")).Targets, 1);
	TSharedPtr<FJsonObject> Remap = MakeShared<FJsonObject>();
	Remap->SetStringField(TEXT("/Game/TeamB/M_B"), TEXT("/Game/TeamA/M_A"));
	TSharedPtr<FJsonObject> Keyed = MakeShared<FJsonObject>();
	Keyed->SetObjectField(TEXT("remap"), Remap);
	TestTrue(TEXT("a JSON key names content too"), CollectPayloadPaths(Keyed, true).Paths.Contains(TEXT("/Game/TeamB/M_B")));
	TestEqual(TEXT("prose with a slash is no path"), Scan(TEXT("note"), TEXT("half is 1 /2 of it")).Paths.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateResolvedValuesTest, "EngineWire.PathGate.ResolvedValues",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The game-thread stage reads every value as a handler roots it, under any key: another team's content named under its
// mount, or through a redirector inside the caller's folder (by a full or a relative path), is refused. A relative
// path under /Game outside the caller's paths is left to the rooting a handler reads it with (Rooting), so the stage
// lets it pass as text whether anything is there or not: the reply is no test of what exists outside. A file on disk in
// their content folder is refused however its path is spelled. A bare name (the resolvers' to judge) and free text
// pass, as does the engine's own content named by a relative path; an unrestricted caller and the folder's own team pass.
bool FMcpPathGateResolvedValuesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpPathGateFixture Fixture;
	UMaterial* Theirs = Fixture.Make<UMaterial>(Fixture.TeamB, TEXT("M_PathGateProbe"));
	UObjectRedirector* Redirector = Fixture.Make<UObjectRedirector>(Fixture.TeamA, TEXT("R_PathGateProbe"));
	Redirector->DestinationObject = Theirs;
	// A chain inside the caller's own folder longer than the hops checked ends where no check judged it. (Not a loop:
	// the engine's own resolve of a redirector follows it without end.)
	UObject* ChainEnd = Fixture.Make<UMaterial>(Fixture.TeamA, TEXT("M_PathGateChainEnd"));
	for (int32 Hop = 9; Hop >= 1; --Hop)
	{
		UObjectRedirector* Link = Fixture.Make<UObjectRedirector>(Fixture.TeamA, FString::Printf(TEXT("R_PathGateChain%d"), Hop));
		Link->DestinationObject = ChainEnd;
		ChainEnd = Link;
	}
	UObjectRedirector* ToOwn = Fixture.Make<UObjectRedirector>(Fixture.TeamA, TEXT("R_PathGateOwn"));
	ToOwn->DestinationObject = Fixture.Make<UMaterial>(Fixture.TeamA, TEXT("M_PathGateOwn"));
	const FString RelativeB = FMcpPathGateFixture::Relative(Fixture.TeamB);
	const auto Refusal = [](const FString& Key, const FString& Value)
	{
		TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
		TSharedPtr<FJsonObject> Nested = MakeShared<FJsonObject>();
		Nested->SetStringField(Key, Value);
		Payload->SetArrayField(TEXT("items"), {MakeShared<FJsonValueObject>(Nested)});
		return McpResolvedPaths::Refusal(Payload);
	};
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.A);
		TestTrue(TEXT("a relative path to their asset passes as text"), Refusal(TEXT("searchText"), RelativeB + TEXT("/M_PathGateProbe")).IsEmpty());
		TestTrue(TEXT("as one to nothing there does"), Refusal(TEXT("searchText"), RelativeB + TEXT("/M_New")).IsEmpty());
		// A file on disk in their content folder, read whole before the value is cut at its spaces: a source file's name
		// with a space or a second dot makes no package, so the folder it sits in is judged.
		const FString ContentDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir()) + RelativeB;
		TestFalse(TEXT("a file in their content folder with a space in its name"), Refusal(TEXT("sourcePath"), ContentDir + TEXT("/SM Secret.fbx")).IsEmpty());
		TestFalse(TEXT("or a second dot"), Refusal(TEXT("sourcePath"), ContentDir + TEXT("/SM.Secret.fbx")).IsEmpty());
		TestFalse(TEXT("one of a list of such files"), Refusal(TEXT("files"), TEXT("/tmp/a.fbx, ") + ContentDir + TEXT("/SM Secret.fbx")).IsEmpty());
		TestFalse(TEXT("relative to the project"), Refusal(TEXT("sourcePath"), TEXT("Content/") + RelativeB + TEXT("/SM Secret.fbx")).IsEmpty());
		TestTrue(TEXT("the same file in its own folder"), Refusal(TEXT("sourcePath"),
			FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir()) + FMcpPathGateFixture::Relative(Fixture.TeamA) + TEXT("/SM Mine.fbx")).IsEmpty());
		TestTrue(TEXT("a file outside every content folder"), Refusal(TEXT("sourcePath"), TEXT("/tmp/My Art/SM Rock.fbx")).IsEmpty());
		TestFalse(TEXT("a relative path to the caller's redirector to theirs"),
			Refusal(TEXT("assets"), FMcpPathGateFixture::Relative(Fixture.TeamA) + TEXT("/R_PathGateProbe")).IsEmpty());
		TestFalse(TEXT("one rooted at its mount, existing or not"), Refusal(TEXT("parentClass"), TEXT("Game/") + RelativeB + TEXT("/Nothing")).IsEmpty());
		TestFalse(TEXT("a redirector in the caller's folder to theirs"), Refusal(TEXT("objectPath"), FMcpPathGateFixture::PathOf(Redirector)).IsEmpty());
		TestTrue(TEXT("without naming where it points"), !Refusal(TEXT("objectPath"), FMcpPathGateFixture::PathOf(Redirector)).Contains(TEXT("TeamB")));
		TestTrue(TEXT("a chain of nine redirectors in the caller's folder"),
			Refusal(TEXT("objectPath"), FMcpPathGateFixture::PathOf(ChainEnd)).Contains(TEXT("redirector chain longer than")));
		TestTrue(TEXT("a redirector to the caller's own content"), Refusal(TEXT("objectPath"), FMcpPathGateFixture::PathOf(ToOwn)).IsEmpty());
		TestTrue(TEXT("a relative path naming nothing"), Refusal(TEXT("name"), RelativeB + TEXT("/M_New")).IsEmpty());
		TestTrue(TEXT("a bare name"), Refusal(TEXT("name"), TEXT("M_PathGateProbe")).IsEmpty());
		// The engine's own content is a reference any caller may name, as handlers root it; its files on disk are not
		// the caller's to write.
		TestTrue(TEXT("the engine's own content by a relative path"), Refusal(TEXT("searchText"), TEXT("Engine/BasicShapes/Cube")).IsEmpty());
		TestFalse(TEXT("a file in the engine's content folder"), Refusal(TEXT("sourcePath"),
			FPaths::ConvertRelativePathToFull(FPaths::EngineContentDir()) + TEXT("BasicShapes/Cube.uasset")).IsEmpty());
		TestTrue(TEXT("free text and a MIME type"), Refusal(TEXT("note"), TEXT("a rock, image/png")).IsEmpty());
	}
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.B);
		TestTrue(TEXT("their own team"), Refusal(TEXT("assets"), RelativeB + TEXT("/M_PathGateProbe")).IsEmpty());
	}
	TestTrue(TEXT("an unrestricted caller"), Refusal(TEXT("assets"), RelativeB + TEXT("/M_PathGateProbe")).IsEmpty());
	return true;
}
#endif
