#include "EngineWireRemoteAccessSettings.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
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
#endif
