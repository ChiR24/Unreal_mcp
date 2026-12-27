// Copyright (c) 2025 EngineWire Contributors
//
// A platform's shader platforms, its renderer settings and the level's Nanite content, as the engine has them.

#include "Platform/McpPlatform.h"

#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Components/StaticMeshComponent.h"
#if __has_include("DataDrivenShaderPlatformInfo.h")
#include "DataDrivenShaderPlatformInfo.h"
#else
#include "RHIDefinitions.h" // held the data-driven shader platform info before
#endif
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DataDrivenPlatformInfoRegistry.h"
#include "Misc/Paths.h"
#if __has_include("RHIStrings.h")
#include "RHIStrings.h"
#else
#include "RHI.h" // held the shader platform strings before
#endif
#include "RenderUtils.h"
#include "StaticMeshResources.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpPlatform
{
namespace
{
// The variables the judge reads, as the platform's config sets them.
const TCHAR* const PfVariables[] = {
	TEXT("r.DynamicGlobalIlluminationMethod"), TEXT("r.ReflectionMethod"), TEXT("r.Shadow.Virtual.Enable"), TEXT("r.RayTracing"), TEXT("r.Nanite.ProjectEnabled"),
	TEXT("r.AllowStaticLighting"), TEXT("r.Mobile.ShadingPath"), TEXT("r.ForwardShading"),
};

// Whether a preview platform's switch (EnabledCVar=ini:Engine:<Platform>:<Section>:<Key>) is on for the project. No switch: on.
bool PfSwitchOn(const FString& Switch)
{
	TArray<FString> Parts;
	Switch.ParseIntoArray(Parts, TEXT(":"));
	if (Parts.Num() != 5 || Parts[0] != TEXT("ini"))
	{
		return true;
	}
	FConfigCacheIni* Config = McpConfigForPlatform(FName(*Parts[2]));
	bool bOn = false;
	return Config && Config->GetBool(*Parts[3], *Parts[4], bOn, GEngineIni) && bOn;
}

// Each shader format a platform's preview platforms name, with its switch, from the platform's DataDrivenPlatformInfo.ini.
TMap<FName, FString> PfPreviewSwitches(const FString& Platform)
{
	TMap<FName, FString> Out;
	for (const FString& Path : {FPaths::Combine(FPaths::EngineConfigDir(), Platform, TEXT("DataDrivenPlatformInfo.ini")),
			 FPaths::Combine(MCP_ENGINE_PLATFORM_EXTENSION_DIR(Platform), TEXT("Config"), TEXT("DataDrivenPlatformInfo.ini"))})
	{
		if (!FPaths::FileExists(Path))
		{
			continue;
		}
		FConfigFile File;
		File.Read(Path);
		for (const auto& Section : AsConst(File))
		{
			FString Name(Section.Key), Format, Owner, Switch;
			if (!Name.StartsWith(TEXT("PreviewPlatform ")) || !File.GetString(*Name, TEXT("ShaderFormat"), Format) || !File.GetString(*Name, TEXT("PlatformName"), Owner) || Owner != Platform)
			{
				continue;
			}
			File.GetString(*Name, TEXT("EnabledCVar"), Switch);
			Out.Add(FName(*Format), Switch);
		}
	}
	return Out;
}

FShaderTarget PfTarget(FName Format, bool bTargeted)
{
	FShaderTarget Out;
	Out.Format = Format.ToString();
	Out.bTargeted = bTargeted;
	const EShaderPlatform Platform = ShaderFormatToLegacyShaderPlatform(Format);
	if (Platform >= SP_NumPlatforms || !FDataDrivenShaderPlatformInfo::IsValid(Platform))
	{
		return Out;
	}
#if MCP_HAS_SHADER_PLATFORM_INFO_NAME
	Out.Name = FDataDrivenShaderPlatformInfo::GetName(Platform).ToString();
#else
	Out.Name = LexToString(Platform);
#endif
	GetFeatureLevelName(FDataDrivenShaderPlatformInfo::GetMaxFeatureLevel(Platform), Out.FeatureLevel);
	Out.bMobile = FDataDrivenShaderPlatformInfo::GetIsMobile(Platform);
	Out.bNanite = FDataDrivenShaderPlatformInfo::GetSupportsNanite(Platform);
	Out.bLumen = FDataDrivenShaderPlatformInfo::GetSupportsLumenGI(Platform);
#if MCP_HAS_PLATFORM_SUPPORTS_VIRTUAL_SHADOW_MAPS
	Out.bVirtualShadows = DoesPlatformSupportVirtualShadowMaps(Platform);
#else
	Out.bVirtualShadows = DoesPlatformSupportNanite(Platform); // virtual shadow maps need Nanite, and run where it does
#endif
	Out.bRayTracing = FDataDrivenShaderPlatformInfo::GetSupportsRayTracing(Platform);
	Out.bInstancedStereo = FDataDrivenShaderPlatformInfo::GetSupportsInstancedStereo(Platform);
	Out.bMultiView = FDataDrivenShaderPlatformInfo::GetSupportsMobileMultiView(Platform);
	Out.bCanCompile = GetTargetPlatformManagerRef().FindShaderFormat(Format) != nullptr;
	return Out;
}
} // namespace

void RereadPlatformConfigs()
{
#if MCP_HAS_CONFIG_CLEAR_OTHER_PLATFORMS
	FConfigCacheIni::ClearOtherPlatformConfigs();
#endif
}

TArray<FShaderTarget> ShaderTargets(const FString& Platform, bool& bOutTargetPlatform)
{
	TArray<FShaderTarget> Out;
	ITargetPlatform* Target = GetTargetPlatformManagerRef().FindTargetPlatform(Platform);
	bOutTargetPlatform = Target != nullptr;
	if (Target)
	{
		TArray<FName> Targeted, Possible;
		Target->GetAllTargetedShaderFormats(Targeted);
		Target->GetAllPossibleShaderFormats(Possible);
		for (const FName Format : Possible)
		{
			Out.Add(PfTarget(Format, Targeted.Contains(Format)));
		}
		return Out;
	}
	// No target platform for it in this editor (its platform support is not installed): its preview platforms name its
	// shader platforms, and their switches say which the project builds for.
	for (const TPair<FName, FString>& Each : PfPreviewSwitches(Platform))
	{
		Out.Add(PfTarget(Each.Key, PfSwitchOn(Each.Value)));
	}
	return Out;
}

FFacts ReadFacts(const FString& Platform, const FString& DeviceProfile, bool& bFound)
{
	RereadPlatformConfigs();
	FFacts Facts;
	Facts.Platform = Platform;
	Facts.DeviceProfile = DeviceProfile;
	TMap<FString, FString> Profile;
	Facts.bDeviceProfileFound = ProfileSettings(Platform, Facts.DeviceProfile, Profile);
	Facts.Targets = ShaderTargets(Platform, Facts.bTargetPlatform);
	bFound = !Facts.Targets.IsEmpty();
	if (ITargetPlatform* Target = GetTargetPlatformManagerRef().FindTargetPlatform(Platform))
	{
		Facts.bSdkInstalled = Target->IsSdkInstalled(false, Facts.SdkDocs);
	}
	for (const TCHAR* Variable : PfVariables)
	{
		Facts.Settings.Add(Variable, PlatformSetting(Platform, Variable, &Profile, &Facts.SettingSources.Add(Variable)));
	}
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (!World)
	{
		return Facts;
	}
	Facts.bBuiltLighting = World->PersistentLevel && World->PersistentLevel->MapBuildData != nullptr;
	TSet<UStaticMesh*> Seen;
	for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
	{
		// A restricted caller reads only the level actors within its paths. A deleted actor's mesh stays for undo, unregistered.
		UStaticMesh* Mesh = It->IsRegistered() && It->GetWorld() == World && McpCapabilityPrincipal::ActiveRequestPermitsObject(*It) ? It->GetStaticMesh() : nullptr;
		if (!Mesh || Seen.Contains(Mesh) || !MCP_STATIC_MESH_NANITE_ENABLED(Mesh))
		{
			continue;
		}
		Seen.Add(Mesh);
		Facts.NaniteMeshes.Add(Mesh->GetPathName());
		// A Nanite mesh's LOD0 render data is its fallback mesh: what a platform without Nanite draws.
		const FStaticMeshRenderData* Data = Mesh->GetRenderData();
		Facts.NaniteFallbackTriangles += Data && Data->LODResources.Num() > 0 ? Data->LODResources[0].GetNumTriangles() : 0;
	}
	return Facts;
}
} // namespace McpPlatform
