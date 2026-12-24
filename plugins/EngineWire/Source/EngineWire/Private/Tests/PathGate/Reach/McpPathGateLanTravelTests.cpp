#include "Domains/Sessions/McpSessionsPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "GameMapsSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateLanTravelTest, "EngineWire.PathGate.LanTravel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateLanTravel
{
const TCHAR* Listen = TEXT("?listen?bIsLanMatch=1?MaxPlayers=4");

// Whether Caller (null: the owner) may travel a Play world to the URL built for MapPath with Options.
bool May(const FMcpCapabilityPrincipal* Caller, const FString& MapPath, const FString& Options = FString())
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpLanTravelRefusal(MapPath, MapPath, MapPath + Listen + Options).IsEmpty();
}

// Whether a host of MapPath by Caller ends before the travel because no map is there.
bool Missing(const FMcpCapabilityPrincipal* Caller, const FString& MapPath)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpLanMapMissing(MapPath);
}

// A map at Path in memory, never saved and open nowhere, gone when this is.
struct FUnsavedMap
{
	FUnsavedMap(FMcpPathGateFixture& Fixture, const FString& Path)
	{
		if (UPackage* Package = McpCreatePackageOrNull(Path))
		{
			Fixture.Packages.Add(Package);
			World = UWorld::CreateWorld(EWorldType::Editor, false, FName(*FPackageName::GetShortName(Path)), Package, true);
		}
	}
	~FUnsavedMap()
	{
		if (World)
		{
			World->DestroyWorld(false);
		}
	}
	UWorld* World = nullptr;
};

// host_lan_server as Caller, the URL built and nothing travelled (executeTravel false), its reply captured.
FMcpCapturedResponse Host(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const FString& MapName, const TCHAR* Id,
	const TCHAR* Options = TEXT(""))
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("mapName"), MapName);
	Body->SetStringField(TEXT("travelOptions"), Options);
	Body->SetBoolField(TEXT("executeTravel"), false);
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&Bridge, Id, &Body]() { HandleHostLanServer(&Bridge, Id, Body, nullptr); }, false);
}

// join_lan_server as Caller with Options, refused before it looks for a session to join from.
FMcpCapturedResponse Join(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const TCHAR* Options, const TCHAR* Id,
	const TCHAR* Address = TEXT("127.0.0.1"))
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("serverAddress"), Address);
	Body->SetStringField(TEXT("travelOptions"), Options);
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&Bridge, Id, &Body]() { HandleJoinLanServer(&Bridge, Id, Body, nullptr); }, false);
}

// The project's game mode aliases. The engine keeps the list private; Project Settings reaches it through its
// reflected property, and so does this test.
TArray<FGameModeName>* AliasesOf(UGameMapsSettings& Maps)
{
	const FArrayProperty* List = FindFProperty<FArrayProperty>(UGameMapsSettings::StaticClass(), TEXT("GameModeClassAliases"));
	const FStructProperty* Entry = List ? CastField<FStructProperty>(List->Inner) : nullptr;
	const bool bAliases = Entry && Entry->Struct && Entry->Struct->GetFName() == FName(TEXT("GameModeName"))
		&& Entry->Struct->GetStructureSize() == sizeof(FGameModeName);
	return bAliases ? List->ContainerPtrToValuePtr<TArray<FGameModeName>>(&Maps) : nullptr;
}

// A map's file on disk, as a full path: what LoadPackage takes in its place.
FString FileOf(const FString& Map)
{
	return FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(Map, FPackageName::GetMapPackageExtension()));
}
}

bool FMcpPathGateLanTravelTest::RunTest(const FString&)
{
	using namespace McpPathGateLanTravel;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("the EngineWire subsystem"), Bridge))
	{
		return false;
	}
	FMcpPathGateFixture Fixture;
	const FString OwnMap = Fixture.TeamA + TEXT("/Maps/L_A");
	const FString OtherMap = Fixture.TeamB + TEXT("/Maps/L_B");
	const FString EngineMap = TEXT("/Engine/Maps/Entry");
	const FUnsavedMap Own(Fixture, OwnMap);
	const FUnsavedMap Other(Fixture, OtherMap);
	if (!TestTrue(TEXT("a map of each team's"), Own.World && Other.World))
	{
		return false;
	}

	// The map, by its package path; any other form the engine's travel takes reaches a map by what exists.
	TestTrue(TEXT("Team A hosts its own map"), May(&Fixture.A, OwnMap));
	TestFalse(TEXT("not Team B's"), May(&Fixture.A, OtherMap));
	TestFalse(TEXT("not Team B's map as its file on disk"), May(&Fixture.A, FileOf(OtherMap)));
	TestFalse(TEXT("nor its own as a file: a held caller names its map by package path"), May(&Fixture.A, FileOf(OwnMap)));
	TestFalse(TEXT("not a bare map name behind the engine's protocol (a registry lookup)"), May(&Fixture.A, TEXT("unreal:L_B")));
	TestFalse(TEXT("not a server's address (a join)"), May(&Fixture.A, TEXT("127.0.0.1:7777")));
	TestFalse(TEXT("not an engine map: a session on one is withheld from Team A"), May(&Fixture.A, EngineMap));

	// A map has to be there: the engine ends the session's world first, and falls back to the project's default map.
	const FString NoMap = Fixture.TeamA + TEXT("/Maps/L_NoSuchMap");
	const FString NotAMap = FMcpPathGateFixture::PathOf(Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("PM_LanTravel")));
	UObjectRedirector* Moved = Fixture.Make<UObjectRedirector>(Fixture.TeamA + TEXT("/Maps"), TEXT("L_Moved"));
	Moved->DestinationObject = Other.World;
	FMcpCapabilityPrincipal OfEngineMaps = Fixture.A;
	OfEngineMaps.AllowedPathPrefixes = {TEXT("/Engine/Maps")};
	TestFalse(TEXT("its own map, never saved, is there"), Missing(&Fixture.A, OwnMap));
	TestFalse(TEXT("a map on disk is found without loading it"), Missing(&OfEngineMaps, EngineMap));
	TestTrue(TEXT("a mistyped map is not"), Missing(&Fixture.A, NoMap));
	TestTrue(TEXT("an asset that is no map is not one"), Missing(&Fixture.A, NotAMap));
	TestTrue(TEXT("nor a redirector to Team B's map"), Missing(&Fixture.A, FMcpPathGateFixture::PathOf(Moved)));
	TestFalse(TEXT("the owner is not asked"), Missing(nullptr, NoMap));

	// The options: those that load something else, record or write are refused by name, the rest pass.
	for (const TCHAR* Option : {TEXT("closed"), TEXT("Failed"), TEXT("restart"), TEXT("restart=1"), TEXT("SeamlessTravel"), TEXT("Mutator=M"),
		TEXT("DemoRec=Take"), TEXT("demorec"), TEXT("NetDriverDef=DemoNetDriver")})
	{
		const FString Given = Option;
		FString Key;
		const FString Named = TEXT("'") + (Given.Split(TEXT("="), &Key, nullptr) ? Key : Given) + TEXT("'");
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		TestTrue(FString::Printf(TEXT("?%s is refused, by its name"), Option),
			McpLanTravelRefusal(OwnMap, OwnMap, OwnMap + Listen + TEXT("?") + Given).Contains(Named));
	}
	TestTrue(TEXT("a player's name, the session's own options and a key of the game's own pass"),
		May(&Fixture.A, OwnMap, TEXT("?Name=Ann?MaxSpectators=2?LAN?NoSeamlessTravel?ClosedBeta=1?RoundTime=90")));
	TestTrue(TEXT("the owner's options are not read"), May(nullptr, OwnMap, TEXT("?DemoRec=Take?closed")));

	// "?-Name" has FURL's constructor remove the project's own player name from its settings, so judging it must not.
	FString NameBefore;
	FString NameAfter;
	const bool bNamed = GConfig->GetString(TEXT("DefaultPlayer"), TEXT("Name"), NameBefore, GGameIni);
	TestFalse(TEXT("an option that removes one is refused"), May(&Fixture.A, OwnMap, TEXT("?Name=x?-Name")));
	TestTrue(TEXT("and the project's player name stands"),
		bNamed && GConfig->GetString(TEXT("DefaultPlayer"), TEXT("Name"), NameAfter, GGameIni) && NameAfter == NameBefore);

	// The game mode: the last game= option, through the project's aliases.
	const FString OtherMode = Fixture.TeamB + TEXT("/GM_B.GM_B_C");
	const FString OwnMode = Fixture.TeamA + TEXT("/GM_A.GM_A_C");
	TestTrue(TEXT("the engine's game mode"), May(&Fixture.A, OwnMap, TEXT("?game=/Script/Engine.GameModeBase")));
	TestTrue(TEXT("its own game mode"), May(&Fixture.A, OwnMap, TEXT("?game=") + OwnMode));
	TestFalse(TEXT("not Team B's game mode"), May(&Fixture.A, OwnMap, TEXT("?game=") + OtherMode));
	TestTrue(TEXT("a later game= wins, as the engine reads it"),
		May(&Fixture.A, OwnMap, TEXT("?game=") + OtherMode + TEXT("?game=/Script/Engine.GameModeBase")));
	TestFalse(TEXT("and an earlier one is overwritten"),
		May(&Fixture.A, OwnMap, TEXT("?game=/Script/Engine.GameModeBase?game=") + OtherMode));

	// The class as the engine reads it: export text by what its outermost quotes hold, a native package by its short name.
	TestTrue(TEXT("its own game mode as export text"),
		May(&Fixture.A, OwnMap, TEXT("?game=BlueprintGeneratedClass'") + OwnMode + TEXT("'")));
	TestFalse(TEXT("not Team B's behind a native class's path"),
		May(&Fixture.A, OwnMap, TEXT("?game=/Script/Engine.BlueprintGeneratedClass'") + OtherMode + TEXT("'")));
	TestFalse(TEXT("nor behind a path of its own, whatever follows the quotes"),
		May(&Fixture.A, OwnMap, TEXT("?game=") + Fixture.TeamA + TEXT("/X'") + OtherMode + TEXT("'_")));
	TestTrue(TEXT("the engine's game mode by its short package name"), May(&Fixture.A, OwnMap, TEXT("?game=Engine.GameModeBase")));
	TestFalse(TEXT("not a short name of no native package"), May(&Fixture.A, OwnMap, TEXT("?game=GM_B.GM_B_C")));

	// A game mode moved away leaves a redirector, which the load follows.
	UObjectRedirector* ToB = Fixture.Make<UObjectRedirector>(Fixture.TeamA, TEXT("GM_MovedToB"));
	ToB->DestinationObject = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("GM_LanTravelB"));
	UObjectRedirector* Within = Fixture.Make<UObjectRedirector>(Fixture.TeamA, TEXT("GM_MovedWithin"));
	Within->DestinationObject = Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("GM_LanTravelA"));
	const FString MovedToB = FMcpPathGateFixture::PathOf(ToB) + TEXT(".GM_MovedToB_C");
	TestFalse(TEXT("not its own path that redirects to Team B's game mode"), May(&Fixture.A, OwnMap, TEXT("?game=") + MovedToB));
	TestTrue(TEXT("a redirector to its own"),
		May(&Fixture.A, OwnMap, TEXT("?game=") + FMcpPathGateFixture::PathOf(Within) + TEXT(".GM_MovedWithin_C")));
	TestTrue(TEXT("the owner starts what the redirector leads to"), May(nullptr, OwnMap, TEXT("?game=") + MovedToB));

	TArray<FGameModeName>* Aliases = AliasesOf(*GetMutableDefault<UGameMapsSettings>());
	if (!TestNotNull(TEXT("the project's game mode aliases"), Aliases))
	{
		return false;
	}
	const int32 AliasesBefore = Aliases->Num();
	FGameModeName ToOther;
	ToOther.Name = TEXT("McpLanTravelOther");
	ToOther.GameMode = FSoftClassPath(OtherMode);
	FGameModeName ToOwn;
	ToOwn.Name = TEXT("McpLanTravelOwn");
	ToOwn.GameMode = FSoftClassPath(OwnMode);
	Aliases->Add(ToOther);
	Aliases->Add(ToOwn);
	TestFalse(TEXT("not an alias the project holds for Team B's game mode"), May(&Fixture.A, OwnMap, TEXT("?game=McpLanTravelOther")));
	TestTrue(TEXT("an alias for its own"), May(&Fixture.A, OwnMap, TEXT("?game=McpLanTravelOwn")));
	TestTrue(TEXT("the owner hosts with either"), May(nullptr, OwnMap, TEXT("?game=McpLanTravelOther")));
	Aliases->SetNum(AliasesBefore);

	// The owner is not held: every form stays as the engine takes it.
	TestTrue(TEXT("the owner hosts Team B's map as a file"), May(nullptr, FileOf(OtherMap)));
	TestTrue(TEXT("and by a bare name"), May(nullptr, TEXT("unreal:L_B")));

	// Through the handler: refused before a URL is built, whatever exists; the owner's reply is as it was.
	const FMcpCapturedResponse ByFile = Host(*Bridge, &Fixture.A, FileOf(OtherMap), TEXT("lan-travel-file"));
	TestEqual(TEXT("Team A's host of Team B's file is refused"), ByFile.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
	TestFalse(TEXT("naming no travel URL"), ByFile.Message.Contains(TEXT("?listen")));
	TestTrue(TEXT("Team A's own URL is built"), Host(*Bridge, &Fixture.A, OwnMap, TEXT("lan-travel-own")).bSuccess);
	TestEqual(TEXT("Team A is told that no map is where it mistyped one"),
		Host(*Bridge, &Fixture.A, NoMap, TEXT("lan-travel-missing")).ErrorCode, FString(TEXT("LEVEL_NOT_FOUND")));
	TestEqual(TEXT("and that its physical material is none"),
		Host(*Bridge, &Fixture.A, NotAMap, TEXT("lan-travel-no-map")).ErrorCode, FString(TEXT("LEVEL_NOT_FOUND")));
	const FMcpCapturedResponse Recording = Host(*Bridge, &Fixture.A, OwnMap, TEXT("lan-travel-record"), TEXT("DemoRec=Take"));
	TestEqual(TEXT("a host that records a replay is refused"), Recording.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
	TestTrue(TEXT("naming the option"), Recording.Message.Contains(TEXT("'DemoRec'")));
	TestEqual(TEXT("and so is a join that loads the default map"),
		Join(*Bridge, &Fixture.A, TEXT("closed"), TEXT("lan-travel-join")).ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
	// An address the engine reads no host from has it load a map by name: refused for every caller.
	for (const FMcpCapabilityPrincipal* Caller : {static_cast<const FMcpCapabilityPrincipal*>(&Fixture.A), static_cast<const FMcpCapabilityPrincipal*>(nullptr)})
	{
		for (const TCHAR* Address : {TEXT("L_B#x"), TEXT("#x"), TEXT("127.0.0.1#x"), TEXT("unreal"), TEXT("localhost"), TEXT("C")})
		{
			TestEqual(FString::Printf(TEXT("a join of '%s' is refused"), Address),
				Join(*Bridge, Caller, TEXT(""), TEXT("lan-travel-join-map"), Address).ErrorCode, FString(TEXT("INVALID_ARGUMENT")));
		}
	}
	TestTrue(TEXT("the owner's URL for a file is built"), Host(*Bridge, nullptr, FileOf(OtherMap), TEXT("lan-travel-owner")).bSuccess);
	TestTrue(TEXT("and one for a map that is not there, with any option"),
		Host(*Bridge, nullptr, NoMap, TEXT("lan-travel-owner-missing"), TEXT("?DemoRec=Take")).bSuccess);
	return true;
}
#endif
