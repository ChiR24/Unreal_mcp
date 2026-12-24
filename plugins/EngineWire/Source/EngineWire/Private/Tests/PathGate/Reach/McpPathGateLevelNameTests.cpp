#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "HAL/FileManager.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#include "UObject/ObjectRedirector.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateLevelNameTest, "EngineWire.PathGate.LevelName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateLevelName
{
// Tool's Action with Name under Key, as Caller (null: the owner), through the in-process dispatch entry, its reply
// captured. createVolume false keeps set_streaming_distance to a read; the other actions do not read it.
FMcpCapturedResponse Ask(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const TCHAR* Tool, const TCHAR* Action,
	const TCHAR* Key, const FString& Name)
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("action"), Action);
	Body->SetStringField(Key, Name);
	Body->SetBoolField(TEXT("createVolume"), false);
	const FString Id = FString::Printf(TEXT("path-gate-level-name-%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&Bridge, &Id, Tool, &Body]() { Bridge.RunHandlerInProcess(Id, Tool, Body, nullptr); }, false);
}

FMcpCapturedResponse Configure(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const FString& Name)
{
	return Ask(Bridge, Caller, TEXT("manage_level_structure"), TEXT("configure_level_streaming"), TEXT("levelName"), Name);
}

FMcpCapturedResponse Volumes(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const FString& Name)
{
	return Ask(Bridge, Caller, TEXT("manage_level_structure"), TEXT("set_streaming_distance"), TEXT("levelName"), Name);
}

// Open lists the level at Package among its sublevels, by an entry that never loads it. The test takes it off again.
ULevelStreamingDynamic* List(UWorld& Open, const FString& Package)
{
	ULevelStreamingDynamic* Entry = NewObject<ULevelStreamingDynamic>(&Open);
	Entry->SetWorldAssetByPackageName(FName(*Package));
	Open.AddStreamingLevel(Entry);
	return Entry;
}
} // namespace McpPathGateLevelName

// A level named by its plain name or a relative path, which the gate reads no content path in. Team A, whose own map is
// open, streamed Team B's map into it by configure_level_streaming levelName "<folder>/TeamB/Maps/L_Secret", and was told
// by LEVEL_NOT_FOUND or success whether that map exists; a plain name also found Team B's sublevel among those the open
// level streams already. Now each is answered as a level that does not exist, on disk or streamed in, and nothing is
// added. Team A's own sublevel is found as before, and the owner finds both.
bool FMcpPathGateLevelNameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateLevelName;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	UWorld* Open = McpHandlerUtils::GetEditorWorldUnheld();
	if (!Bridge || !Open || McpHandlerUtils::IsPlaySessionRunning())
	{
		AddError(TEXT("No editor subsystem or editor level, or Play runs; the level names cannot be proven here."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	FMcpCapabilityPrincipal Own = Fixture.A;
	Own.AllowedPathPrefixes = {Open->GetOutermost()->GetName(), Fixture.TeamA}; // the open map alone, not its folder
	const FString NotFound = TEXT("LEVEL_NOT_FOUND");
	const TArray<ULevelStreaming*> Before = Open->GetStreamingLevels();
	const bool bWasDirty = Open->GetOutermost()->IsDirty();

	// Team B's map on disk. Looking for a map asks only whether its file is there, so the file need hold no map.
	const FString File = FPackageName::LongPackageNameToFilename(Fixture.TeamB + TEXT("/L_Secret"), FPackageName::GetMapPackageExtension());
	const bool bOnDisk = FFileHelper::SaveStringToFile(FString(TEXT("a map's file")), *File) &&
		FPackageName::DoesPackageExist(Fixture.TeamB + TEXT("/L_Secret"));
	TestTrue(TEXT("Team B's map is on disk"), bOnDisk);
	if (bOnDisk)
	{
		const FMcpCapturedResponse Secret = Configure(*Bridge, &Own, Fixture.Relative(Fixture.TeamB) + TEXT("/L_Secret"));
		const FMcpCapturedResponse Nothing = Configure(*Bridge, &Own, Fixture.Relative(Fixture.TeamB) + TEXT("/L_Absent"));
		const FMcpCapturedResponse Around = Configure(*Bridge, &Own, Fixture.Relative(Fixture.TeamA) + TEXT("/../TeamB/L_Secret"));
		TestEqual(TEXT("Team B's map on disk is not found"), Secret.ErrorCode, NotFound);
		TestEqual(TEXT("as one that does not exist is not"), Nothing.ErrorCode, NotFound);
		TestEqual(TEXT("in the same words"), Secret.Message.Replace(TEXT("L_Secret"), TEXT("L_Absent")), Nothing.Message);
		TestEqual(TEXT("nor by a way round through Team A's own folder"), Around.ErrorCode, NotFound);
		TestEqual(TEXT("and none is streamed into the open level"), Open->GetStreamingLevels().Num(), Before.Num());
	}
	IFileManager::Get().DeleteDirectory(*FPaths::GetPath(FPaths::GetPath(File)), false, true); // the fixture's own root folder

	// A sublevel of each team's in the open level, named by its plain name.
	ULevelStreamingDynamic* const Ours = List(*Open, Fixture.TeamA + TEXT("/L_NameOurs"));
	List(*Open, Fixture.TeamB + TEXT("/L_NameTheirs"));
	// And one whose entry names a redirector in Team A's folder, which leads to content of Team B's.
	UObjectRedirector* Alias = Fixture.Make<UObjectRedirector>(Fixture.TeamA, TEXT("L_NameAlias"));
	Alias->DestinationObject = Fixture.Make<UMaterial>(Fixture.TeamB, TEXT("M_NameTheirs"));
	List(*Open, Fixture.TeamA + TEXT("/L_NameAlias"));
	TestEqual(TEXT("Team B's sublevel is not found by its name"), Volumes(*Bridge, &Own, TEXT("L_NameTheirs")).ErrorCode, NotFound);
	const FMcpCapturedResponse Remove = Ask(*Bridge, &Own, TEXT("manage_level"), TEXT("remove_sublevel"), TEXT("levelPath"), TEXT("L_NameTheirs"));
	TestEqual(TEXT("nor to be removed"), Remove.ErrorCode, FString(TEXT("SUBLEVEL_NOT_FOUND")));
	TestTrue(TEXT("where the refusal names Team A's own (") + Remove.Message + TEXT(")"), Remove.Message.Contains(TEXT("/L_NameOurs")));
	TestFalse(TEXT("but not the one that leads to Team B's"), Remove.Message.Contains(TEXT("L_NameAlias")));
	TestEqual(TEXT("nor one its own folder only redirects to"), Volumes(*Bridge, &Own, TEXT("L_NameAlias")).ErrorCode, NotFound);
	TestTrue(TEXT("which the owner finds"), Volumes(*Bridge, nullptr, TEXT("L_NameAlias")).bSuccess);
	TestTrue(TEXT("Team A's own is"), Volumes(*Bridge, &Own, TEXT("L_NameOurs")).bSuccess);
	TestTrue(TEXT("the owner finds Team A's"), Volumes(*Bridge, nullptr, TEXT("L_NameOurs")).bSuccess);
	TestTrue(TEXT("and Team B's"), Volumes(*Bridge, nullptr, TEXT("L_NameTheirs")).bSuccess);

	// Team A's entry with a level of Team B's loaded, as when the engine has followed a redirector that is gone since.
	UPackage* const LoadedPackage = McpCreatePackageOrNull(Fixture.TeamB + TEXT("/L_NameLoaded"));
	UWorld* const Loaded = LoadedPackage ? UWorld::CreateWorld(EWorldType::Editor, false, TEXT("L_NameLoaded"), LoadedPackage, true) : nullptr;
	const FObjectProperty* const LoadedLevel = FindFProperty<FObjectProperty>(ULevelStreaming::StaticClass(), TEXT("LoadedLevel"));
	if (TestTrue(TEXT("a level of Team B's to load"), Loaded && LoadedLevel))
	{
		Fixture.Packages.Add(LoadedPackage);
		LoadedLevel->SetObjectPropertyValue_InContainer(Ours, Loaded->PersistentLevel);
		TestEqual(TEXT("Team A's own is not found while a level of Team B's is loaded for it"), Volumes(*Bridge, &Own, TEXT("L_NameOurs")).ErrorCode, NotFound);
		LoadedLevel->SetObjectPropertyValue_InContainer(Ours, nullptr);
		TestTrue(TEXT("and is again after"), Volumes(*Bridge, &Own, TEXT("L_NameOurs")).bSuccess);
		Loaded->DestroyWorld(false);
	}

	const TArray<ULevelStreaming*> After = Open->GetStreamingLevels();
	for (ULevelStreaming* Level : After)
	{
		if (!Before.Contains(Level)) Open->RemoveStreamingLevel(Level);
	}
	Open->GetOutermost()->SetDirtyFlag(bWasDirty);
	return true;
}
#endif
