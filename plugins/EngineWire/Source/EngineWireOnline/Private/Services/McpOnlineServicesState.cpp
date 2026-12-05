// Copyright (c) 2025 EngineWire Contributors
//
// Online services as the loaded config holds them (GEngineIni, the hierarchy the game reads), the project's plugins
// and the modules running in this editor. EOS's settings are read from their config section, not its settings class,
// so they are read where the EOS plugin is not running yet.

#include "Services/McpOnlineServices.h"

#include "Config/McpIniEdit.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"
#include "ProjectDescriptor.h"

namespace McpOnlineServices
{
namespace
{
const TCHAR* const EosSection = TEXT("/Script/OnlineSubsystemEOS.EOSSettings");

FString OsString(const TCHAR* Section, const TCHAR* Key)
{
	FString Value;
	GConfig->GetString(Section, Key, Value, GEngineIni);
	return Value;
}

bool OsBool(const TCHAR* Section, const TCHAR* Key, bool bDefault)
{
	bool bValue = bDefault;
	GConfig->GetBool(Section, Key, bValue, GEngineIni);
	return bValue;
}
} // namespace

bool PluginOn(const FString& Plugin)
{
	const TSharedPtr<IPlugin> Found = IPluginManager::Get().FindPlugin(Plugin);
	if (!Found)
	{
		return false;
	}
	const FProjectDescriptor* Project = IProjectManager::Get().GetCurrentProject();
	const FPluginReferenceDescriptor* Ref = Project ? Project->Plugins.FindByPredicate([&Plugin](const FPluginReferenceDescriptor& Each) { return Each.Name == Plugin; }) : nullptr;
	return Ref ? Ref->bEnabled : Found->IsEnabled();
}

FFacts ReadFacts()
{
	FFacts Out;
	Out.Service = CanonicalService(OsString(TEXT("OnlineSubsystem"), TEXT("DefaultPlatformService")));
	Out.ServicePlugin = SubsystemPlugin(Out.Service);
	if (!Out.Service.IsEmpty())
	{
		Out.bServicePluginExists = IPluginManager::Get().FindPlugin(Out.ServicePlugin).IsValid();
		Out.bServicePlugin = PluginOn(Out.ServicePlugin);
		Out.bServiceDisabled = !OsBool(*(TEXT("OnlineSubsystem") + Out.Service), TEXT("bEnabled"), true);
		Out.bServiceLoaded = FModuleManager::Get().IsModuleLoaded(*Out.ServicePlugin);
	}
	Out.Services = OsString(TEXT("OnlineServices"), TEXT("DefaultServices"));
	for (const FString& Plugin : ServicesPlugins(Out.Services))
	{
		Out.ServicesPlugin = Out.ServicesPlugin.IsEmpty() ? Plugin : Out.ServicesPlugin;
		Out.bServicesPlugin |= PluginOn(Plugin);
	}
	Out.bVoice = OsBool(TEXT("OnlineSubsystem"), TEXT("bHasVoiceEnabled"), false);
	Out.bVoicePlugin = PluginOn(TEXT("EOSVoiceChat"));
	Out.bEosRtc = OsBool(EosSection, TEXT("bUseEOSRTC"), true);
	Out.bUseEas = OsBool(EosSection, TEXT("bUseEAS"), false);
	Out.bUseConnect = OsBool(EosSection, TEXT("bUseEOSConnect"), false);
	Out.DefaultArtifact = OsString(EosSection, TEXT("DefaultArtifactName"));
	TArray<FString> Lines;
	GConfig->GetArray(EosSection, TEXT("Artifacts"), Lines, GEngineIni);
	for (const FString& Line : Lines)
	{
		const TMap<FString, FString> Fields = McpIniEdit::ParseStruct(Line);
		const auto Field = [&Fields](const TCHAR* Name) { const FString* Found = Fields.Find(Name); return Found ? *Found : FString(); };
		const FString Key = Field(TEXT("ClientEncryptionKey"));
		Out.Artifacts.Add({Field(TEXT("ArtifactName")), Field(TEXT("ProductId")), Field(TEXT("SandboxId")), Field(TEXT("DeploymentId")), Field(TEXT("ClientId")),
			Field(TEXT("ClientSecret")), Key.IsEmpty() ? Field(TEXT("EncryptionKey")) : Key});
	}

	Out.PlatformConfigName = OsString(TEXT("EOSSDK"), TEXT("DefaultPlatformConfigName"));
	const FString Named = TEXT("EOSSDK.Platform.") + Out.PlatformConfigName;
	Out.bPlatformConfig = (!Out.PlatformConfigName.IsEmpty() && !OsString(*Named, TEXT("ProductId")).IsEmpty()) || !OsString(TEXT("OnlineServices.EOS"), TEXT("ProductId")).IsEmpty();
	TArray<FString> Sections;
	GConfig->GetSectionNames(GEngineIni, Sections);
	for (const FString& Section : Sections)
	{
		FString Key;
		if ((Section.StartsWith(TEXT("EOSSDK.Platform.")) || Section == TEXT("OnlineServices.EOS")) && GConfig->GetString(*Section, TEXT("EncryptionKey"), Key, GEngineIni))
		{
			Out.DenylistedKeys.Add(Section);
		}
	}
	Out.SteamAppId = OsString(TEXT("OnlineSubsystemSteam"), TEXT("SteamDevAppId"));
	return Out;
}
} // namespace McpOnlineServices
