// Copyright (c) 2025 EngineWire Contributors
//
// XR facts turned into problems and notes.

#include "Xr/McpXr.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpXr
{
namespace
{
struct FXrText
{
	const TCHAR* Check;
	bool bProblem;
	const TCHAR* Text;
};

const FXrText XrTexts[] = {
	{TEXT("no_xr_runtime"), true, TEXT("No XR runtime plugin is enabled (OpenXR or a vendor's, one with an HMD module): the game cannot open a headset. configure_xr enableOpenXR turns OpenXR on.")},
	{TEXT("stereo_two_passes"), true, TEXT("Stereo renders each eye in its own pass (instanced stereo on desktop, mobile multi-view on mobile is off): every draw call is made twice.")},
	{TEXT("motion_blur_on"), true, TEXT("Motion blur is on by default: it smears the image against head motion, which the headset vendors' comfort guidance rules out.")},
	{TEXT("camera_not_locked_to_hmd"), true, TEXT("The player pawn's cameras do not follow the headset (bLockToHmd off): the view does not move with the head.")},
	{TEXT("screen_space_ui"), true, TEXT("UI drawn in screen space (widgets added to the viewport or a player's screen, a HUD canvas, screen-space widget components): a headset shows none of it, only the monitor's mirror does. Put it on a world-space widget component or a stereo layer.")},
	{TEXT("native_hud"), false, TEXT("The game mode's HUD is a C++ class: if it overrides DrawHUD it draws in screen space, which a headset does not show.")},
	{TEXT("no_pawn"), false, TEXT("The level's game mode spawns no pawn class: the pawn checks were skipped.")},
	{TEXT("no_camera_on_pawn"), false, TEXT("The player pawn has no camera: the view is the pawn's own, with no camera to lock to the headset.")},
	{TEXT("no_motion_controllers"), false, TEXT("The player pawn has no motion controller components: the hands are not tracked.")},
	{TEXT("temporal_anti_aliasing"), false, TEXT("Temporal anti-aliasing (TAA or TSR) blurs in a headset: the XR template uses MSAA, which needs forward shading.")},
	{TEXT("deferred_shading"), false, TEXT("Deferred shading: forward shading is cheaper per eye and is what MSAA needs (the XR template's choice).")},
	{TEXT("lumen_at_xr_rate"), false, TEXT("Lumen global illumination rarely fits a stereo frame at headset refresh rates (frameBudgetMs).")},
	{TEXT("not_start_in_vr"), false, TEXT("The game does not start in VR (Start in VR is off): it opens on the monitor until asked for stereo.")},
	{TEXT("no_hmd_connected"), false, TEXT("No XR system is running in this editor (no headset was found at start): these checks read the project; nothing ran on a device.")},
};

int32 XrInt(const FFacts& Facts, const TCHAR* Variable, int32 Default)
{
	const FString* Value = Facts.Settings.Find(Variable);
	// Ini lines hold numbers or, for bool settings, True and False.
	return !Value || Value->IsEmpty() ? Default : Value->IsNumeric() ? FCString::Atoi(**Value) : Value->ToBool() ? 1 : 0;
}
} // namespace

TSharedPtr<FJsonObject> Verify(const FFacts& Facts)
{
	TMap<FString, TArray<FString>> At;
	auto Add = [&At](const TCHAR* Check, const FString& Where) { At.FindOrAdd(Check).AddUnique(Where); };
	if (Facts.Runtimes.IsEmpty())
	{
		Add(TEXT("no_xr_runtime"), Facts.Platform);
	}
	if (Facts.bMobile ? Facts.bOneMultiView && XrInt(Facts, TEXT("vr.MobileMultiView"), 0) == 0 : Facts.bOneInstancedStereo && XrInt(Facts, TEXT("vr.InstancedStereo"), 0) == 0)
	{
		Add(TEXT("stereo_two_passes"), Facts.bMobile ? TEXT("vr.MobileMultiView") : TEXT("vr.InstancedStereo"));
	}
	if (XrInt(Facts, TEXT("r.DefaultFeature.MotionBlur"), 1) != 0)
	{
		Add(TEXT("motion_blur_on"), TEXT("r.DefaultFeature.MotionBlur"));
	}
	for (const FString& Camera : Facts.UnlockedCameras)
	{
		Add(TEXT("camera_not_locked_to_hmd"), Facts.Pawn + TEXT(".") + Camera);
	}
	for (const FString& Each : Facts.ScreenSpaceUi)
	{
		Add(TEXT("screen_space_ui"), Each);
	}
	if (!Facts.bPawnFound)
	{
		Add(TEXT("no_pawn"), Facts.Platform);
	}
	else
	{
		if (Facts.Cameras == 0)
		{
			Add(TEXT("no_camera_on_pawn"), Facts.Pawn);
		}
		if (Facts.MotionControllers == 0)
		{
			Add(TEXT("no_motion_controllers"), Facts.Pawn);
		}
	}
	const int32 Aa = Facts.bMobile ? XrInt(Facts, TEXT("r.Mobile.AntiAliasing"), 1) : XrInt(Facts, TEXT("r.AntiAliasingMethod"), 4);
	if (Facts.bMobile ? Aa == 2 : Aa == 2 || Aa == 4)
	{
		Add(TEXT("temporal_anti_aliasing"), Facts.bMobile ? TEXT("r.Mobile.AntiAliasing") : TEXT("r.AntiAliasingMethod"));
	}
	if (Facts.bMobile ? XrInt(Facts, TEXT("r.Mobile.ShadingPath"), 0) == 1 : XrInt(Facts, TEXT("r.ForwardShading"), 0) == 0)
	{
		Add(TEXT("deferred_shading"), Facts.bMobile ? TEXT("r.Mobile.ShadingPath") : TEXT("r.ForwardShading"));
	}
	if (XrInt(Facts, TEXT("r.DynamicGlobalIlluminationMethod"), 0) == 1)
	{
		Add(TEXT("lumen_at_xr_rate"), TEXT("r.DynamicGlobalIlluminationMethod"));
	}
	if (!Facts.NativeHud.IsEmpty())
	{
		Add(TEXT("native_hud"), Facts.NativeHud);
	}
	if (!Facts.bStartInVR)
	{
		Add(TEXT("not_start_in_vr"), TEXT("bStartInVR"));
	}
	if (!Facts.bHmdConnected)
	{
		Add(TEXT("no_hmd_connected"), Facts.Platform);
	}
	TArray<TSharedPtr<FJsonValue>> Problems, Notes, Plugins, Runtimes;
	for (const FXrText& Each : XrTexts)
	{
		if (const TArray<FString>* Places = At.Find(Each.Check))
		{
			McpFindings::Finding(Each.bProblem ? Problems : Notes, Each.Check, Places->Num(), Each.Text, *Places);
		}
	}
	for (const FString& Each : Facts.XrPlugins)
	{
		Plugins.Add(MakeShared<FJsonValueString>(Each));
	}
	for (const FString& Each : Facts.Runtimes)
	{
		Runtimes.Add(MakeShared<FJsonValueString>(Each));
	}
	const TSharedPtr<FJsonObject> Settings = MakeShared<FJsonObject>();
	for (const TPair<FString, FString>& Each : Facts.Settings)
	{
		Settings->SetStringField(Each.Key, Each.Value);
	}
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetStringField(TEXT("platform"), Facts.Platform);
	Out->SetBoolField(TEXT("mobile"), Facts.bMobile);
	Out->SetArrayField(TEXT("xrPlugins"), Plugins);
	Out->SetArrayField(TEXT("runtimes"), Runtimes);
	Out->SetBoolField(TEXT("hmdConnected"), Facts.bHmdConnected);
	Out->SetStringField(TEXT("activeXrSystem"), Facts.ActiveSystem);
	Out->SetBoolField(TEXT("startInVR"), Facts.bStartInVR);
	Out->SetStringField(TEXT("pawn"), Facts.Pawn);
	Out->SetNumberField(TEXT("cameras"), Facts.Cameras);
	Out->SetNumberField(TEXT("motionControllers"), Facts.MotionControllers);
	Out->SetObjectField(TEXT("settings"), Settings);
	const TSharedPtr<FJsonObject> Sources = MakeShared<FJsonObject>();
	for (const TPair<FString, FString>& Each : Facts.SettingSources)
	{
		Sources->SetStringField(Each.Key, Each.Value);
	}
	Out->SetObjectField(TEXT("settingSources"), Sources);
	Out->SetStringField(TEXT("deviceProfile"), Facts.bDeviceProfileFound ? Facts.DeviceProfile : FString());
	Out->SetNumberField(TEXT("blueprintsScanned"), Facts.BlueprintsScanned);
	Out->SetNumberField(TEXT("refreshHz"), Facts.RefreshHz);
	Out->SetNumberField(TEXT("frameBudgetMs"), McpFindings::Round(1000.0 / Facts.RefreshHz, 0.01));
	return Out;
}
} // namespace McpXr
