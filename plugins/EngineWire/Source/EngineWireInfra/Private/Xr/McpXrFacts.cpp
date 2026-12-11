// Copyright (c) 2025 EngineWire Contributors
//
// The XR runtimes this editor has, the platform's XR settings, and the player pawn's cameras and motion controllers.

#include "Xr/McpXr.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Camera/CameraComponent.h"
#include "Editor.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/WorldSettings.h"
#include "GameMapsSettings.h"
#include "IXRTrackingSystem.h"
#include "Engine/Engine.h"
#include "ModuleDescriptor.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/ConfigCacheIni.h"
#include "MotionControllerComponent.h"
#include "Components/WidgetComponent.h"
#include "Platform/McpPlatform.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpXr
{
namespace
{
const TCHAR* const XrVariables[] = {
	TEXT("vr.InstancedStereo"), TEXT("vr.MobileMultiView"), TEXT("r.ForwardShading"), TEXT("r.AntiAliasingMethod"), TEXT("r.MSAACount"),
	TEXT("r.DefaultFeature.MotionBlur"), TEXT("r.Mobile.AntiAliasing"), TEXT("r.DynamicGlobalIlluminationMethod"), TEXT("r.Mobile.ShadingPath"),
};

// The pawn's components as a spawned pawn has them: the native ones on its default object and each Blueprint layer's templates.
TArray<UActorComponent*> XrComponents(UClass* Pawn)
{
	TArray<UActorComponent*> Out;
	Pawn->GetDefaultObject<AActor>()->GetComponents(Out);
	for (UClass* Layer = Pawn; Layer; Layer = Layer->GetSuperClass())
	{
		const UBlueprintGeneratedClass* Generated = Cast<UBlueprintGeneratedClass>(Layer);
		if (Generated && Generated->SimpleConstructionScript)
		{
			for (const USCS_Node* Node : Generated->SimpleConstructionScript->GetAllNodes())
			{
				if (Node && Node->ComponentTemplate)
				{
					Out.Add(Node->ComponentTemplate);
				}
			}
		}
	}
	return Out;
}

// The game mode the editor level plays: its world's override, else the project's.
const AGameModeBase* XrMode()
{
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	UClass* Mode = World && World->GetWorldSettings() ? World->GetWorldSettings()->DefaultGameMode.Get() : nullptr;
	if (!Mode)
	{
		Mode = LoadClass<AGameModeBase>(nullptr, *UGameMapsSettings::GetGlobalDefaultGameMode());
	}
	return Mode ? Mode->GetDefaultObject<AGameModeBase>() : nullptr;
}
} // namespace

FFacts ReadFacts(const FString& Platform, const FString& DeviceProfile, int32 MaxBlueprints)
{
	McpPlatform::RereadPlatformConfigs();
	FFacts Facts;
	Facts.Platform = Platform;
	Facts.DeviceProfile = DeviceProfile;
	TMap<FString, FString> Profile;
	Facts.bDeviceProfileFound = McpPlatform::ProfileSettings(Platform, Facts.DeviceProfile, Profile);
	// An XR runtime plugin carries an HMD module (OpenXR's OpenXRHMD, a vendor's <Vendor>HMD). Which one runs is decided
	// at engine start: the engine keeps the HMD module that found a connected headset and drops the rest, so the
	// project's runtimes are its plugins', and the one running is the engine's XR system.
	for (const TSharedRef<IPlugin>& Each : IPluginManager::Get().GetEnabledPlugins())
	{
		if (Each->GetDescriptor().Category != TEXT("Virtual Reality"))
		{
			continue;
		}
		Facts.XrPlugins.Add(Each->GetName());
		if (Each->GetDescriptor().Modules.ContainsByPredicate([](const FModuleDescriptor& Module) { return Module.Name.ToString().EndsWith(TEXT("HMD")); }))
		{
			Facts.Runtimes.Add(Each->GetName());
		}
	}
	if (GEngine && GEngine->XRSystem.IsValid())
	{
		Facts.ActiveSystem = GEngine->XRSystem->GetSystemName().ToString();
		Facts.bHmdConnected = true;
	}
	if (FConfigCacheIni* Config = McpConfigForPlatform(FName(*Platform)))
	{
		Config->GetBool(TEXT("/Script/EngineSettings.GeneralProjectSettings"), TEXT("bStartInVR"), Facts.bStartInVR, GGameIni);
	}
	// A device profile can force stereo at start (r.ForceStartInVR, as the stand-alone headsets' profiles do).
	const FString* Forced = Profile.Find(TEXT("r.ForceStartInVR"));
	Facts.bStartInVR |= Forced && FCString::Atoi(**Forced) != 0;
	for (const TCHAR* Variable : XrVariables)
	{
		Facts.Settings.Add(Variable, McpPlatform::PlatformSetting(Platform, Variable, &Profile, &Facts.SettingSources.Add(Variable)));
	}
	bool bTargetPlatform = false;
	for (const McpPlatform::FShaderTarget& Each : McpPlatform::ShaderTargets(Platform, bTargetPlatform))
	{
		if (Each.bTargeted)
		{
			Facts.bMobile |= Each.bMobile;
			Facts.bOneMultiView |= Each.bMultiView;
			Facts.bOneInstancedStereo |= Each.bInstancedStereo;
		}
	}
	Facts.ScreenSpaceUi = ScreenSpaceCalls(MaxBlueprints, Facts.BlueprintsScanned);
	const AGameModeBase* Mode = XrMode();
	const FString Canvas = CanvasHud(Mode ? Mode->HUDClass.Get() : nullptr, &Facts.NativeHud);
	if (!Canvas.IsEmpty())
	{
		Facts.ScreenSpaceUi.Add(Canvas);
	}
	UClass* Pawn = Mode ? Mode->DefaultPawnClass.Get() : nullptr;
	Facts.bPawnFound = Pawn != nullptr;
	if (!Pawn)
	{
		return Facts;
	}
	Facts.Pawn = Pawn->GetPathName();
	for (UActorComponent* Each : XrComponents(Pawn))
	{
		if (const UCameraComponent* Camera = Cast<UCameraComponent>(Each))
		{
			++Facts.Cameras;
			if (!Camera->bLockToHmd)
			{
				Facts.UnlockedCameras.Add(Camera->GetName());
			}
		}
		Facts.MotionControllers += Each->IsA<UMotionControllerComponent>() ? 1 : 0;
		const UWidgetComponent* Widget = Cast<UWidgetComponent>(Each);
		if (Widget && Widget->GetWidgetSpace() == EWidgetSpace::Screen)
		{
			Facts.ScreenSpaceUi.Add(FString::Printf(TEXT("%s.%s is a screen-space widget component"), *Facts.Pawn, *Widget->GetName()));
		}
	}
	return Facts;
}
} // namespace McpXr
