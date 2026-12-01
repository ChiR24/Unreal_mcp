// Copyright (c) 2025 EngineWire Contributors
//
// The judge of build distribution: settings that leave UBA/Horde on but unable to help, or that hang a build.

#include "Build/McpBuild.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace McpBuild
{
namespace
{
void BdAdd(TArray<TSharedPtr<FJsonValue>>& To, const TCHAR* Check, const FString& Text, const TArray<FString>& At = {})
{
	TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("check"), Check);
	Row->SetNumberField(TEXT("count"), FMath::Max(1, At.Num()));
	Row->SetStringField(TEXT("text"), Text);
	TArray<TSharedPtr<FJsonValue>> List;
	for (const FString& Each : At)
	{
		List.Add(MakeShared<FJsonValueString>(Each));
	}
	Row->SetArrayField(TEXT("at"), List);
	To.Add(MakeShared<FJsonValueObject>(Row));
}

FString BdValue(const TMap<FString, FSetting>& Map, const TCHAR* Key)
{
	const FSetting* Found = Map.Find(Key);
	return Found ? Found->Value : FString();
}

bool BdTrue(const TMap<FString, FSetting>& Map, const TCHAR* Key, bool bDefault)
{
	const FSetting* Found = Map.Find(Key);
	return Found ? Found->Value.ToBool() : bDefault;
}

TSharedPtr<FJsonObject> BdSettings(const TMap<FString, FSetting>& Map)
{
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	for (const TPair<FString, FSetting>& Each : Map)
	{
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("value"), Each.Value.Value);
		Row->SetStringField(TEXT("source"), Each.Value.Source.IsEmpty() ? TEXT("default") : *Each.Value.Source);
		Out->SetObjectField(Each.Key, Row);
	}
	return Out;
}
} // namespace

TSharedPtr<FJsonObject> Verify(const FFacts& Facts)
{
	TArray<TSharedPtr<FJsonValue>> Problems, Notes;
	const FString Server = BdValue(Facts.Horde, TEXT("Server"));
	const FString Provider = BdValue(Facts.Horde, TEXT("Provider"));
	const FString Enabled = BdValue(Facts.Horde, TEXT("Enabled"));
	if (Facts.bHordeEnabled && Server.IsEmpty())
	{
		BdAdd(Problems, TEXT("horde_without_server"), FString::Printf(TEXT("UBA/Horde is enabled (%s) but no Horde server is named: set ServerUrl in [%s] of the Engine ini, or Server in a BuildConfiguration.xml's Horde section."), *Provider, *Provider));
	}
	if (Facts.bHordeEnabled && Facts.bProbed && !Facts.bReachable)
	{
		BdAdd(Problems, TEXT("horde_unreachable"), FString::Printf(TEXT("The Horde server does not answer (%s): builds and shaders get no remote help and fall back to this machine."), *Facts.ProbeError), {Server});
	}
	if (Facts.bHordeEnabled && !Facts.bUbaPlugin)
	{
		BdAdd(Problems, TEXT("uba_controller_off"), TEXT("UBA/Horde is enabled but the UbaController plugin is off: the editor's shader compiles never reach Horde (code builds still can). Enable the plugin."));
	}
	if (Facts.bHordeEnabled && !BdTrue(Facts.Ubt, TEXT("BuildConfiguration.bAllowUBAExecutor"), true))
	{
		BdAdd(Problems, TEXT("ubt_uba_off"), TEXT("UBA/Horde is enabled but UnrealBuildTool's bAllowUBAExecutor is false: code builds do not use UBA, so Horde helps shaders only."), {Facts.Ubt[TEXT("BuildConfiguration.bAllowUBAExecutor")].Source});
	}
	if (Facts.bHordeEnabled && BdTrue(Facts.Ubt, TEXT("UnrealBuildAccelerator.bDisableRemote"), false))
	{
		BdAdd(Problems, TEXT("ubt_remote_off"), TEXT("UBA/Horde is enabled but UnrealBuildAccelerator bDisableRemote is true: code builds run on this machine only."), {Facts.Ubt[TEXT("UnrealBuildAccelerator.bDisableRemote")].Source});
	}
	if (!Facts.bHordeEnabled && BdTrue(Facts.Ubt, TEXT("UnrealBuildAccelerator.bForceBuildAllRemote"), false))
	{
		BdAdd(Problems, TEXT("force_remote_without_helpers"), TEXT("bForceBuildAllRemote is true with no Horde provider enabled: every remote-capable action waits for a remote agent that never comes, and the build hangs."), {Facts.Ubt[TEXT("UnrealBuildAccelerator.bForceBuildAllRemote")].Source});
	}
	if (!Facts.bHordeEnabled && Facts.ShaderController.IsEmpty())
	{
		BdAdd(Notes, TEXT("distribution_off"), TEXT("No build distribution: code builds run through UBA on this machine and shaders on local workers. A Horde server (an [Uba.Provider.Horde] section with Enabled=True and ServerUrl) lends remote helpers to both."));
	}
	if ((Enabled.Equals(TEXT("BuildMachineOnly"), ESearchCase::IgnoreCase) || Enabled.Equals(TEXT("EnabledForBuildMachineOnly"), ESearchCase::IgnoreCase)) && !Facts.bBuildMachine)
	{
		BdAdd(Notes, TEXT("build_machines_only"), TEXT("The Horde provider is enabled for build machines only, and this is not one (-BUILDMACHINE)."));
	}
	if (!Facts.bAllowDistributedShaders)
	{
		BdAdd(Notes, TEXT("shader_distribution_disabled"), TEXT("Distributed shader compiling is off (r.ShaderCompiler.AllowDistributedCompilation 0 or -NoRemoteShaderCompile)."));
	}
	if (BdValue(Facts.Horde, TEXT("ConnectionMode")).Equals(TEXT("Relay"), ESearchCase::IgnoreCase) && BdValue(Facts.Horde, TEXT("Encryption")).IsEmpty())
	{
		BdAdd(Notes, TEXT("relay_implies_aes"), TEXT("Relay connections are encrypted: AES is used although no Encryption is set."));
	}
	if (Facts.Horde.Contains(TEXT("Enabled")) && Facts.Horde[TEXT("Enabled")].Source.Contains(TEXT("deprecated")))
	{
		BdAdd(Notes, TEXT("deprecated_enabled_key"), TEXT("[UbaController] Enabled is deprecated since 5.6: name an enabled provider in [UbaController] +Providers instead."));
	}
	const bool bUbaRuns = Facts.ShaderController.StartsWith(TEXT("UBA"));
	if (Facts.bHordeEnabled && Facts.bUbaPlugin && !bUbaRuns)
	{
		BdAdd(Notes, TEXT("restart_to_apply"), TEXT("The settings enable UBA/Horde but the running editor's UBA controller is not in use: the engine reads them at start, so restart the editor."));
	}
	TArray<FString> ProjectOnly;
	for (const TPair<FString, FSetting>& Each : Facts.Ubt)
	{
		if (Each.Key.StartsWith(TEXT("Horde.")) && !Facts.XmlRead.IsEmpty() && Each.Value.Source == Facts.XmlLooked.Last())
		{
			ProjectOnly.Add(Each.Key);
		}
	}
	if (!ProjectOnly.IsEmpty())
	{
		BdAdd(Notes, TEXT("project_xml_ubt_only"), TEXT("Horde settings in the project's BuildConfiguration.xml reach UnrealBuildTool only: the editor's shader compiles do not read that file."), ProjectOnly);
	}
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetBoolField(TEXT("hordeEnabled"), Facts.bHordeEnabled);
	Out->SetObjectField(TEXT("horde"), BdSettings(Facts.Horde));
	Out->SetBoolField(TEXT("tokenSet"), Facts.bTokenSet);
	Out->SetBoolField(TEXT("buildMachine"), Facts.bBuildMachine);
	Out->SetObjectField(TEXT("ubt"), BdSettings(Facts.Ubt));
	TArray<TSharedPtr<FJsonValue>> Read, Controllers;
	for (const FString& Each : Facts.XmlRead)
	{
		Read.Add(MakeShared<FJsonValueString>(Each));
	}
	Out->SetArrayField(TEXT("xmlFiles"), Read);
	for (const FController& Each : Facts.Controllers)
	{
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("name"), Each.Name);
		Row->SetBoolField(TEXT("supported"), Each.bSupported);
		Controllers.Add(MakeShared<FJsonValueObject>(Row));
	}
	Out->SetArrayField(TEXT("controllers"), Controllers);
	Out->SetStringField(TEXT("shaderController"), Facts.ShaderController);
	Out->SetBoolField(TEXT("ubaControllerPlugin"), Facts.bUbaPlugin);
	TSharedPtr<FJsonObject> Probe = MakeShared<FJsonObject>();
	Probe->SetBoolField(TEXT("probed"), Facts.bProbed);
	Probe->SetBoolField(TEXT("reachable"), Facts.bReachable);
	Probe->SetNumberField(TEXT("httpStatus"), Facts.HttpStatus);
	Probe->SetStringField(TEXT("serverVersion"), Facts.ServerVersion);
	Probe->SetStringField(TEXT("error"), Facts.ProbeError);
	Out->SetObjectField(TEXT("probe"), Probe);
	return Out;
}
} // namespace McpBuild
