#include "EngineWireRemoteAccessSettings.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

// ENGINEWIRE_REMOTE_URL allows remote clients for one run only: no save of the settings made during that run may carry
// it into the next start.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteRunOnlySwitchTest, "EngineWire.RemoteAccess.RunOnlySwitch.NotSaved",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteRunOnlySwitchTest::RunTest(const FString& Parameters)
{
	const FBoolProperty* RunOnly = FindFProperty<FBoolProperty>(UEngineWireRemoteAccessSettings::StaticClass(),
		GET_MEMBER_NAME_CHECKED(UEngineWireRemoteAccessSettings, bAllowRemoteClientsThisRun));
	if (!TestNotNull(TEXT("the run-only switch exists"), RunOnly))
	{
		return false;
	}
	TestFalse(TEXT("it is not a config property, so no settings save writes it"), RunOnly->HasAnyPropertyFlags(CPF_Config));
	TestTrue(TEXT("and it is transient"), RunOnly->HasAnyPropertyFlags(CPF_Transient));

	// A settings object of the test's own, saved as an edit in Project Settings saves (every config property), to a file
	// of its own: the editor's settings and its config files stay as they were.
	UEngineWireRemoteAccessSettings* Probe = NewObject<UEngineWireRemoteAccessSettings>(GetTransientPackage());
	Probe->bAllowRemoteClients = false;
	Probe->bAllowRemoteClientsThisRun = true;
	TestTrue(TEXT("on for this run, remote clients are allowed"), Probe->AllowsRemoteClients());
	const FString File = FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("McpRunOnlySwitch"), TEXT(".ini"));
	Probe->SaveConfig(CPF_Config, *File, GConfig, false);
	FString Saved;
	const bool bRead = FFileHelper::LoadFileToString(Saved, *File);
	IFileManager::Get().Delete(*File);
	GConfig->UnloadFile(File);
	if (!TestTrue(TEXT("the save wrote the settings"), bRead && Saved.Contains(TEXT("AccessTokenMinutes="))))
	{
		return false;
	}
	TestTrue(TEXT("with Allow Remote Clients as the owner set it (off)"), Saved.Contains(TEXT("bAllowRemoteClients=False")));
	TestFalse(TEXT("and nothing of the run-only switch"), Saved.Contains(TEXT("ThisRun")));

	// In an editor started with the variable, it left the saved switch as the project's config has it.
	if (FPlatformMisc::GetEnvironmentVariable(TEXT("ENGINEWIRE_REMOTE_URL")).TrimStartAndEnd().IsEmpty())
	{
		AddInfo(TEXT("ENGINEWIRE_REMOTE_URL is not set in this editor: its own start is not checked."));
		return true;
	}
	bool bConfigured = false;
	GConfig->GetBool(*UEngineWireRemoteAccessSettings::StaticClass()->GetPathName(), TEXT("bAllowRemoteClients"), bConfigured, GGameIni);
	TestEqual(TEXT("ENGINEWIRE_REMOTE_URL left Allow Remote Clients as the config has it"),
		GetDefault<UEngineWireRemoteAccessSettings>()->bAllowRemoteClients, bConfigured);
	return true;
}

// Allow Remote Clients comes with the project's DefaultGame.ini to every teammate's checkout: it lets cloud apps in only
// on a machine where remote access was switched on.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRemoteMachineSwitchTest, "EngineWire.RemoteAccess.RunOnlySwitch.ThisMachine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteMachineSwitchTest::RunTest(const FString& Parameters)
{
	const FString Folder = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("McpMachineSwitch"), FGuid::NewGuid().ToString());
	const FString File = FPaths::Combine(Folder, TEXT("remote-access-switch.txt"));
	const McpRemoteStore::FTestScope Isolated;
	UEngineWireRemoteAccessSettings* Settings = GetMutableDefault<UEngineWireRemoteAccessSettings>();
	const bool bWasAllowed = Settings->bAllowRemoteClients;
	const bool bWasThisRun = Settings->bAllowRemoteClientsThisRun;
	{
		const McpRemoteConfig::FMachineFolderScope Here(Folder);
		// A teammate's checkout: the project's settings allow remote clients, nobody switched it on here.
		Settings->bAllowRemoteClients = true;
		Settings->bAllowRemoteClientsThisRun = false;
		McpRemoteConfig::NoteSettingsEdited();
		TestFalse(TEXT("allowed only in the project's settings, remote clients are not allowed here"), Settings->AllowsRemoteClients());
		const FMcpRemoteConfig Off = McpRemoteConfig::Get();
		TestFalse(TEXT("so nothing is served and no tunnel runs"), Off.bAsked || Off.bEnabled || Off.bTunnel);
		TestTrue(TEXT("and the status says where to switch it on"), Off.Problem.Contains(TEXT("Connect AI Apps")));

		TestFalse(TEXT("nothing is recorded for this machine"), IFileManager::Get().FileExists(*File));

		Settings->bAllowRemoteClientsThisRun = true;
		TestTrue(TEXT("ENGINEWIRE_REMOTE_URL's run needs no switch here"), Settings->AllowsRemoteClients());
		TestFalse(TEXT("and records none"), IFileManager::Get().FileExists(*File));
		Settings->bAllowRemoteClientsThisRun = false;

		McpRemoteConfig::CarryOverEarlierUse();
		TestFalse(TEXT("with no sign that remote access was used here, it does not count as switched on"),
			Settings->AllowsRemoteClients() || IFileManager::Get().FileExists(*File));

		FString Text;
		McpRemoteConfig::SetOnForThisMachine(true);
		TestTrue(TEXT("switched on here, remote clients are allowed"), Settings->AllowsRemoteClients() && McpRemoteConfig::Get().bAsked);
		TestTrue(TEXT("recorded as on in this machine's Saved/MCP"),
			FFileHelper::LoadFileToString(Text, *File) && Text.StartsWith(TEXT("on\n")));
		McpRemoteConfig::SetOnForThisMachine(false);
		TestFalse(TEXT("switched off here, they are not"), Settings->AllowsRemoteClients() || McpRemoteConfig::Get().bAsked);
		TestTrue(TEXT("recorded as off"), FFileHelper::LoadFileToString(Text, *File) && Text.StartsWith(TEXT("off\n")));
	}
	{
		// Read afresh, as at the next start: the record decides.
		const McpRemoteConfig::FMachineFolderScope Again(Folder);
		TestFalse(TEXT("after a restart, off stays off"), Settings->AllowsRemoteClients());

		// Off, but its record cannot be written (a folder is in the way): off for this run, and the owner is told so.
		TestTrue(TEXT("a switch that is recorded says nothing"), McpRemoteConfig::SetOnForThisMachine(true).IsEmpty());
		IFileManager::Get().Delete(*File);
		IFileManager::Get().MakeDirectory(*File, true);
		AddExpectedError(TEXT("could not be written"), EAutomationExpectedErrorFlags::Contains, 1);
		const FString Problem = McpRemoteConfig::SetOnForThisMachine(false);
		TestFalse(TEXT("one that is not still switches it off"), Settings->AllowsRemoteClients());
		TestTrue(FString::Printf(TEXT("and says it holds for this run only (%s)"), *Problem),
			Problem.Contains(TEXT("off for this run of the editor only")) && Problem.Contains(FPaths::ConvertRelativePathToFull(File)));
	}
	// Used here before each machine had a switch: an app registered, or the built-in tunnel ran (both kept in Saved/MCP).
	// A tunnel folder with no tunnel in it (a server that never allocated one) is no sign of use.
	const TPair<const TCHAR*, bool> Signs[] = { { TEXT("remote-clients.json"), true },
		{ TEXT("tunnel/tunnel.example.test/tunnel.json"), true }, { TEXT("tunnel/tunnel.example.test/token"), false } };
	for (const TPair<const TCHAR*, bool>& Sign : Signs)
	{
		const FString Used = FPaths::Combine(Folder, TEXT("used"), FGuid::NewGuid().ToString());
		const McpRemoteConfig::FMachineFolderScope Before(Used);
		TestTrue(TEXT("the sign is made"), FFileHelper::SaveStringToFile(TEXT("{}"), *FPaths::Combine(Used, Sign.Key)));
		McpRemoteConfig::CarryOverEarlierUse();
		TestEqual(FString::Printf(TEXT("%s in this machine's Saved/MCP: whether remote access counts as switched on here"), Sign.Key),
			Settings->AllowsRemoteClients(), Sign.Value);
	}
	Settings->bAllowRemoteClients = bWasAllowed;
	Settings->bAllowRemoteClientsThisRun = bWasThisRun;
	McpRemoteConfig::NoteSettingsEdited();
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	return true;
}
#endif
