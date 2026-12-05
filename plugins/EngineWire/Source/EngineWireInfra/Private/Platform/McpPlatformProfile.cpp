// Copyright (c) 2025 EngineWire Contributors
//
// A platform's settings as one of its device profiles runs it. The engine emulates another platform's device profile
// for previews by visiting every console variable that platform would set at that profile (its ini sections, its
// scalability levels expanded, the profile and its parents' CVars); a setting found there is what the device runs,
// over the project's renderer settings line.

#include "Platform/McpPlatform.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "DeviceProfiles/DeviceProfile.h"
#include "DeviceProfiles/DeviceProfileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"

namespace McpPlatform
{
TArray<FString> DeviceProfilesOf(const FString& Platform)
{
	TArray<FString> Out;
	for (const UDeviceProfile* Each : UDeviceProfileManager::Get().Profiles)
	{
		if (Each && Each->DeviceType == Platform)
		{
			Out.Add(Each->GetName());
		}
	}
	Out.Sort();
	return Out;
}

bool ProfileSettings(const FString& Platform, FString& InOutProfile, TMap<FString, FString>& OutCVars)
{
	OutCVars.Reset();
	if (InOutProfile.IsEmpty())
	{
		// A platform's base profile carries its name (Android, IOS, Windows...).
		InOutProfile = Platform;
	}
	UDeviceProfile* Profile = UDeviceProfileManager::Get().FindProfile(InOutProfile, false);
	if (!Profile || Profile->DeviceType != Platform)
	{
		return false;
	}
#if ALLOW_OTHER_PLATFORM_CONFIG
	// Expanded once and kept by the profile: dropped first so ini lines written since are seen.
	Profile->ClearAllExpandedCVars();
	OutCVars = Profile->GetAllExpandedCVars();
#else
	Profile->ForEachConsolidatedCVar([&OutCVars](const FString& Name, const FString& Value) { OutCVars.Add(Name, Value); return true; });
#endif
	return true;
}

FString PlatformSetting(const FString& Platform, const TCHAR* Variable, const TMap<FString, FString>* Profile, FString* OutSource)
{
	// The platform's own hierarchy as the cook reads it from disk (the running platform's too: GConfig also holds this
	// session's changes and the user's saved settings, which a cook does not see).
	FString Value, Source = TEXT("default");
	FConfigCacheIni* Config = McpConfigForPlatform(FName(*Platform));
	if (Config && Config->GetString(TEXT("/Script/Engine.RendererSettings"), Variable, Value, GEngineIni))
	{
		Source = TEXT("config");
	}
	else if (IConsoleVariable* Found = IConsoleManager::Get().FindConsoleVariable(Variable))
	{
#if MCP_HAS_CVAR_GET_DEFAULT_VALUE
		Value = Found->GetDefaultValue();
#else
		// This engine keeps no default for a console variable: its value now is what the platform starts from.
		Value = Found->GetString();
		Source = TEXT("current");
#endif
	}
	// The same setting may be spelled 1 in one place and True in another.
	auto Number = [](const FString& Text) { return Text.IsNumeric() ? FCString::Atod(*Text) : Text.ToBool() ? 1.0 : 0.0; };
	const FString* Device = Profile ? Profile->Find(Variable) : nullptr;
	if (Device && !Device->IsEmpty() && (Value.IsEmpty() || Number(*Device) != Number(Value)))
	{
		Value = *Device;
		Source = TEXT("deviceProfile");
	}
	if (OutSource)
	{
		*OutSource = Source;
	}
	return Value;
}
} // namespace McpPlatform
