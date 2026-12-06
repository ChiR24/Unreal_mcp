// Copyright (c) 2025 EngineWire Contributors
//
// The UBA/Horde settings resolved as UnrealBuildTool and the editor resolve them (BuildConfiguration.xml files, the
// Engine ini, the command line), the distributed build controllers this editor registers, and the one shaders use.

#include "Build/McpBuild.h"

#include "DistributedBuildControllerInterface.h"
#include "Features/IModularFeatures.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Platform/McpPlatform.h"
#include "XmlFile.h"

namespace McpBuild
{
namespace
{
const TCHAR* const UbtBuildKeys[] = {TEXT("bAllowUBAExecutor"), TEXT("bAllowUBALocalExecutor"), TEXT("bAllowXGE"), TEXT("bAllowFASTBuild"), TEXT("bAllowSNDBS"), TEXT("MaxParallelActions")};
const TCHAR* const UbtUbaKeys[] = {TEXT("bDisableRemote"), TEXT("bForceBuildAllRemote"), TEXT("MaxWorkers"), TEXT("bDisableHorde"), TEXT("bLinkRemote")};
// The Horde keys the editor reads from XML, by XML tag, and the setting each sets.
const TCHAR* const HordeXml[][2] = {{TEXT("Server"), TEXT("Server")}, {TEXT("Pool"), TEXT("Pool")}, {TEXT("Cluster"), TEXT("Cluster")}, {TEXT("ConnectionMode"), TEXT("ConnectionMode")},
	{TEXT("Encryption"), TEXT("Encryption")}};
// The provider section's keys (each also read with a Uba prefix), and the setting each sets.
const TCHAR* const HordeIni[][2] = {{TEXT("ServerUrl"), TEXT("Server")}, {TEXT("Pool"), TEXT("Pool")}, {TEXT("Cluster"), TEXT("Cluster")}, {TEXT("ConnectionMode"), TEXT("ConnectionMode")},
	{TEXT("Encryption"), TEXT("Encryption")}, {TEXT("MaxCores"), TEXT("MaxCores")}, {TEXT("MaxWorkers"), TEXT("MaxWorkers")}};
const TCHAR* const HordeCmd[][2] = {{TEXT("UBAHorde="), TEXT("Server")}, {TEXT("UBAHordePool="), TEXT("Pool")}, {TEXT("UBAHordeCluster="), TEXT("Cluster")},
	{TEXT("UBAHordeConnectionMode="), TEXT("ConnectionMode")}, {TEXT("UBAHordeEncryption="), TEXT("Encryption")}, {TEXT("UBAHordeMaxCores="), TEXT("MaxCores")}, {TEXT("UBAHordeMaxWorkers="), TEXT("MaxWorkers")}};

// The files in the order UnrealBuildTool reads them (XmlConfig.cs), later ones winning; the project's last, UBT's only.
TArray<TPair<FString, bool>> BdXmlFiles()
{
	TArray<TPair<FString, bool>> Out;
	const TCHAR* File = TEXT("BuildConfiguration.xml");
	if (!FApp::IsEngineInstalled())
	{
		Out.Add({FPaths::Combine(FPaths::EngineDir(), TEXT("Restricted"), TEXT("NotForLicensees"), TEXT("Programs"), TEXT("UnrealBuildTool"), File), true});
		Out.Add({FPaths::Combine(FPaths::EngineDir(), TEXT("Saved"), TEXT("UnrealBuildTool"), File), true});
	}
#if MCP_HAS_APPLICATION_SETTINGS_CONTEXT
	using FContext = FPlatformProcess::ApplicationSettingsContext;
	const FString SettingsDirs[] = {FPlatformProcess::GetApplicationSettingsDir(FContext{FContext::Context::ApplicationSpecific, false}),
		FPlatformProcess::GetApplicationSettingsDir(FContext{FContext::Context::RoamingUser, false})};
#else
	const FString SettingsDirs[] = {FPlatformProcess::ApplicationSettingsDir()};
#endif
	for (const FString& Dir : SettingsDirs)
	{
		if (!Dir.IsEmpty())
		{
			Out.Add({FPaths::Combine(Dir, TEXT("Unreal Engine"), TEXT("UnrealBuildTool"), File), true});
		}
	}
	for (const TCHAR* Dir : {FPlatformProcess::UserSettingsDir(), FPlatformProcess::UserDir()})
	{
		if (Dir && *Dir)
		{
			Out.Add({FPaths::Combine(Dir, TEXT("Unreal Engine"), TEXT("UnrealBuildTool"), File), true});
		}
	}
	Out.Add({FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("UnrealBuildTool"), File), false});
	return Out;
}

// A string from the provider section, or with a Uba prefix on the key, as the editor reads them.
bool BdIni(FConfigCacheIni& Config, const FString& Section, const TCHAR* Key, FString& Out)
{
	return Config.GetString(*Section, Key, Out, GEngineIni) || Config.GetString(*Section, *FString::Printf(TEXT("Uba%s"), Key), Out, GEngineIni);
}
} // namespace

bool ReadXml(const FString& Text, const FString& Source, bool bEditor, FFacts& Facts)
{
	FXmlFile Xml(Text, EConstructMethod::ConstructFromBuffer);
	const FXmlNode* Root = Xml.IsValid() ? Xml.GetRootNode() : nullptr;
	if (!Root || Root->GetTag() != TEXT("Configuration"))
	{
		return false;
	}
	auto Take = [&Facts, &Source](const FXmlNode* Section, const TCHAR* Key, const FString& As) {
		const FXmlNode* Node = Section ? Section->FindChildNode(Key) : nullptr;
		if (Node)
		{
			Facts.Ubt.Add(As, {Node->GetContent().TrimStartAndEnd(), Source});
		}
	};
	const FXmlNode* Build = Root->FindChildNode(TEXT("BuildConfiguration"));
	for (const TCHAR* Key : UbtBuildKeys)
	{
		// bAllowUBALocalExecutor is the older name of bAllowUBAExecutor (5.8 deprecates it).
		Take(Build, Key, FCString::Strcmp(Key, TEXT("bAllowUBALocalExecutor")) == 0 ? FString(TEXT("BuildConfiguration.bAllowUBAExecutor")) : FString::Printf(TEXT("BuildConfiguration.%s"), Key));
	}
	const FXmlNode* Uba = Root->FindChildNode(TEXT("UnrealBuildAccelerator"));
	for (const TCHAR* Key : UbtUbaKeys)
	{
		Take(Uba, Key, FString::Printf(TEXT("UnrealBuildAccelerator.%s"), Key));
	}
	const FXmlNode* Horde = Root->FindChildNode(TEXT("Horde"));
	for (const auto& Each : HordeXml)
	{
		Take(Horde, Each[0], FString::Printf(TEXT("Horde.%s"), Each[0]));
		const FXmlNode* Node = Horde && bEditor ? Horde->FindChildNode(Each[0]) : nullptr;
		if (Node)
		{
			Facts.Horde.Add(Each[1], {Node->GetContent().TrimStartAndEnd(), Source});
		}
	}
	const FXmlNode* Disable = Horde ? Horde->FindChildNode(TEXT("bDisableHorde")) : nullptr;
	if (Disable && bEditor && Disable->GetContent().TrimStartAndEnd().Equals(TEXT("true"), ESearchCase::IgnoreCase))
	{
		Facts.Horde.Add(TEXT("Enabled"), {TEXT("Disabled"), Source});
	}
	Facts.bTokenSet |= bEditor && Horde && Horde->FindChildNode(TEXT("Token"));
	return true;
}

bool EnabledValue(const FString& Value, bool bBuildMachine)
{
	return Value.Equals(TEXT("True"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("Enabled"), ESearchCase::IgnoreCase) ||
		(bBuildMachine && (Value.Equals(TEXT("BuildMachineOnly"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("EnabledForBuildMachineOnly"), ESearchCase::IgnoreCase)));
}

FFacts ReadFacts()
{
	FFacts Facts;
	Facts.bBuildMachine = GIsBuildMachine;
	for (const TPair<FString, bool>& Each : BdXmlFiles())
	{
		// Two of the folders are one on some platforms (Linux's ~/.config): a file is read once.
		const FString Path = FPaths::ConvertRelativePathToFull(Each.Key);
		if (Facts.XmlLooked.Contains(Path))
		{
			continue;
		}
		Facts.XmlLooked.Add(Path);
		FString Text;
		if (FPaths::FileExists(Path) && FFileHelper::LoadFileToString(Text, *Path) && ReadXml(Text, Path, Each.Value, Facts))
		{
			Facts.XmlRead.Add(Path);
		}
	}
	// The Engine ini as it is on disk now (the engine reads it once at start).
	McpPlatform::RereadPlatformConfigs();
	FConfigCacheIni* Config = FConfigCacheIni::ForPlatform(FName(FPlatformProperties::IniPlatformName()));
	Config = Config ? Config : GConfig;
	const TCHAR* Cmd = FCommandLine::Get();
	TArray<FString> Providers;
	Config->GetArray(TEXT("UbaController"), Facts.bBuildMachine ? TEXT("BuildMachineProviders") : TEXT("Providers"), Providers, GEngineIni);
	FString Override;
	if (FParse::Value(Cmd, TEXT("UBAProviders="), Override) && Override.ParseIntoArray(Providers, TEXT("+")) > 0)
	{
		Facts.Horde.Add(TEXT("Provider"), {Providers[0], TEXT("CMD")});
	}
	else if (FParse::Param(Cmd, TEXT("UBARelay")))
	{
		Facts.Horde.Add(TEXT("Provider"), {TEXT("Uba.Provider.Horde.Relay"), TEXT("CMD")});
	}
	else
	{
		Facts.Horde.Add(TEXT("Provider"), Providers.IsEmpty() ? FSetting{TEXT("Uba.Provider.Horde"), FString()} : FSetting{Providers[0], TEXT("INI")});
	}
	const FString Section = Facts.Horde[TEXT("Provider")].Value;
	FString Value;
	if (BdIni(*Config, Section, TEXT("Enabled"), Value))
	{
		Facts.Horde.Add(TEXT("Enabled"), {Value, TEXT("INI")});
	}
	if (BdIni(*Config, TEXT("UbaController"), TEXT("Enabled"), Value))
	{
		Facts.Horde.Add(TEXT("Enabled"), {Value, TEXT("INI ([UbaController] Enabled, deprecated since 5.6)")});
	}
	for (const auto& Each : HordeIni)
	{
		if (BdIni(*Config, Section, Each[0], Value))
		{
			Facts.Horde.Add(Each[1], {Value, TEXT("INI")});
		}
	}
	Facts.bTokenSet |= BdIni(*Config, Section, TEXT("Token"), Value) && !Value.IsEmpty();
	for (const auto& Each : HordeCmd)
	{
		if (FParse::Value(Cmd, Each[0], Value))
		{
			Facts.Horde.Add(Each[1], {Value, TEXT("CMD")});
		}
	}
	Facts.bTokenSet |= FParse::Value(Cmd, TEXT("UBAHordeToken="), Value);
	if (FParse::Param(Cmd, TEXT("UBADisableHorde")) || FParse::Param(Cmd, TEXT("UBAEnableHorde")))
	{
		Facts.Horde.Add(TEXT("Enabled"), {FParse::Param(Cmd, TEXT("UBADisableHorde")) ? TEXT("False") : TEXT("True"), TEXT("CMD")});
	}
	const FSetting* Enabled = Facts.Horde.Find(TEXT("Enabled"));
	Facts.bHordeEnabled = Enabled && EnabledValue(Enabled->Value, Facts.bBuildMachine);
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("UbaController"));
	Facts.bUbaPlugin = Plugin.IsValid() && Plugin->IsEnabled();
	const IConsoleVariable* Allow = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ShaderCompiler.AllowDistributedCompilation"));
	Facts.bAllowDistributedShaders = !FParse::Param(Cmd, TEXT("NoRemoteShaderCompile")) && (!Allow || Allow->GetInt() != 0);
	// The shader compiler's pick (FShaderCompilingManager::FindRemoteCompilerController): a supported UBA controller,
	// else XGE, else any other supported one.
	int32 Best = -1;
	for (IDistributedBuildController* Each : IModularFeatures::Get().GetModularFeatureImplementations<IDistributedBuildController>(IDistributedBuildController::GetModularFeatureType()))
	{
		if (!Each)
		{
			continue;
		}
		FController Row{Each->GetName(), Each->IsSupported()};
		const int32 Rank = Row.Name.StartsWith(TEXT("UBA")) ? 2 : Row.Name.StartsWith(TEXT("XGE")) ? 1 : 0;
		if (Row.bSupported && Facts.bAllowDistributedShaders && Rank > Best)
		{
			Best = Rank;
			Facts.ShaderController = Row.Name;
		}
		Facts.Controllers.Add(Row);
	}
	return Facts;
}
} // namespace McpBuild
