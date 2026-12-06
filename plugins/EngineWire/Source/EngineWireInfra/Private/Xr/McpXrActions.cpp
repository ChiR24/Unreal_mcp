// Copyright (c) 2025 EngineWire Contributors
//
// verify_xr judges the project for a headset on a platform (the running one unless named). configure_xr sets the XR
// template's choices (one-pass stereo, no motion blur, and on request forward shading with MSAA, Start in VR and the
// OpenXR plugin), writes them to the project's DefaultEngine.ini and DefaultGame.ini, and answers with the same checks,
// read back through the platform's config so a platform ini that overrides a line shows.

#include "Xr/McpXr.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DataDrivenPlatformInfoRegistry.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Platform/McpPlatform.h"

namespace McpXr
{
namespace
{
FString XrPlatform(const TSharedPtr<FJsonObject>& Payload)
{
	const FString Asked = GetJsonStringField(Payload, TEXT("platform"));
	return Asked.IsEmpty() ? FString(FPlatformProperties::IniPlatformName()) : Asked;
}

FFacts XrRead(const TSharedPtr<FJsonObject>& Payload)
{
	FFacts Facts = ReadFacts(XrPlatform(Payload), GetJsonStringField(Payload, TEXT("deviceProfile")), FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("maxBlueprints"), 500)), 1, 5000));
	Facts.RefreshHz = FMath::Clamp(GetJsonNumberField(Payload, TEXT("refreshHz"), 90.0), 30.0, 240.0);
	return Facts;
}

// A platform named that this engine does not know is refused, not judged with empty settings. Empty when known.
FString UnknownPlatform(const TSharedPtr<FJsonObject>& Payload)
{
	const FString Platform = XrPlatform(Payload);
	TArray<FString> Known;
	for (const auto& Each : FDataDrivenPlatformInfoRegistry::GetAllPlatformInfos())
	{
		if (Each.Key.ToString().Equals(Platform, ESearchCase::IgnoreCase))
		{
			return FString();
		}
		Known.Add(Each.Key.ToString());
	}
	return FString::Printf(TEXT("No platform named '%s'. This engine knows: %s."), *Platform, *FString::Join(Known, TEXT(", ")));
}

// What configure_xr changed, put back when a later write fails: the files as they were, the session's config values,
// and the project descriptor, so a refusal leaves the project as it found it.
struct FXrPutBack
{
	TMap<FString, TOptional<FString>> Files; // full path -> text before (unset: the file did not exist)
	struct FValue
	{
		FString Section, Key, Branch;
		TOptional<FString> Was;
	};
	TArray<FValue> Values;
	bool bProject = false;

	void File(const FString& Path)
	{
		if (!Files.Contains(Path))
		{
			FString Text;
			Files.Add(Path, FFileHelper::LoadFileToString(Text, *Path) ? TOptional<FString>(Text) : TOptional<FString>());
		}
	}
	void Value(const TCHAR* Section, const TCHAR* Key, const FString& Branch)
	{
		FString Was;
		Values.Add({Section, Key, Branch, GConfig->GetString(Section, Key, Was, Branch) ? TOptional<FString>(Was) : TOptional<FString>()});
	}
	void Restore()
	{
		for (const TPair<FString, TOptional<FString>>& Each : Files)
		{
			if (Each.Value.IsSet())
			{
				FFileHelper::SaveStringToFile(Each.Value.GetValue(), *Each.Key);
			}
			else
			{
				IFileManager::Get().Delete(*Each.Key, false, true, true);
			}
		}
		for (int32 Index = Values.Num() - 1; Index >= 0; --Index)
		{
			const FValue& Each = Values[Index];
			if (Each.Was.IsSet())
			{
				GConfig->SetString(*Each.Section, *Each.Key, *Each.Was.GetValue(), Each.Branch);
			}
			else
			{
				GConfig->RemoveKey(*Each.Section, *Each.Key, Each.Branch);
			}
		}
		if (bProject)
		{
			IProjectManager::Get().LoadProjectFile(FPaths::GetProjectFilePath()); // the descriptor as the restored file holds it
		}
	}
};

// One line of an ini section written in place (the rest kept), set in GConfig for this session, and read back from disk.
bool XrWrite(FXrPutBack& PutBack, const FString& Name, const TCHAR* Section, const TCHAR* Key, const FString& Value, const FString& Branch)
{
	const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectConfigDir() / Name);
	PutBack.File(File);
	PutBack.Value(Section, Key, Branch);
	FConfigFile Line;
	Line.SetString(Section, Key, *Value);
	Line.UpdateSinglePropertyInSection(*File, Key, Section);
	GConfig->SetString(Section, Key, *Value, Branch);
	FConfigFile OnDisk;
	OnDisk.Read(File);
	FString Stored;
	return OnDisk.GetString(Section, Key, Stored) && Stored == Value;
}
} // namespace

bool HandleVerifyXr(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString Unknown = UnknownPlatform(Payload);
	if (!Unknown.IsEmpty())
	{
		Bridge.SendAutomationError(Socket, RequestId, Unknown, TEXT("PLATFORM_NOT_FOUND"));
		return true;
	}
	const FFacts Facts = XrRead(Payload);
	if (Payload->HasField(TEXT("deviceProfile")) && !Facts.bDeviceProfileFound)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s has no device profile named '%s'. Its profiles: %s."), *Facts.Platform, *Facts.DeviceProfile,
			*FString::Join(McpPlatform::DeviceProfilesOf(Facts.Platform), TEXT(", "))), TEXT("DEVICE_PROFILE_NOT_FOUND"));
		return true;
	}
	const TSharedPtr<FJsonObject> Result = Verify(Facts);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("XR checked for %s (%d runtimes): %s."), *Facts.Platform, Facts.Runtimes.Num(),
		*Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}

bool HandleConfigureXr(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString Unknown = UnknownPlatform(Payload);
	if (!Unknown.IsEmpty() || McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
	{
		Bridge.SendAutomationError(Socket, RequestId, !Unknown.IsEmpty() ? Unknown : FString(TEXT("configure_xr writes the project's config files and descriptor, which are "
			"outside this caller's paths. Nothing was changed.")), !Unknown.IsEmpty() ? TEXT("PLATFORM_NOT_FOUND") : TEXT("PATH_NOT_PERMITTED"));
		return true;
	}
	const TCHAR* Renderer = TEXT("/Script/Engine.RendererSettings");
	TArray<TPair<const TCHAR*, FString>> Lines;
	const FString OnePass = GetJsonBoolField(Payload, TEXT("oneEyePass"), true) ? TEXT("True") : TEXT("False");
	Lines.Add({TEXT("vr.InstancedStereo"), OnePass});
	Lines.Add({TEXT("vr.MobileMultiView"), OnePass});
	Lines.Add({TEXT("r.DefaultFeature.MotionBlur"), GetJsonBoolField(Payload, TEXT("motionBlur"), false) ? TEXT("True") : TEXT("False")});
	if (Payload->HasField(TEXT("forwardShading")))
	{
		Lines.Add({TEXT("r.ForwardShading"), GetJsonBoolField(Payload, TEXT("forwardShading")) ? TEXT("True") : TEXT("False")});
	}
	if (GetJsonBoolField(Payload, TEXT("msaa"), false))
	{
		Lines.Add({TEXT("r.AntiAliasingMethod"), TEXT("3")});
		Lines.Add({TEXT("r.MSAACount"), TEXT("4")});
		Lines.Add({TEXT("r.Mobile.AntiAliasing"), TEXT("3")});
	}
	TArray<TSharedPtr<FJsonValue>> Changed;
	auto Note = [&Changed](const FString& Setting, const FString& To) {
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("setting"), Setting);
		Row->SetStringField(TEXT("to"), To);
		Changed.Add(MakeShared<FJsonValueObject>(Row));
	};
	// All or nothing: a write that fails puts back every one made before it.
	FXrPutBack PutBack;
	const auto Fail = [&](const FString& Why, const TCHAR* Code)
	{
		PutBack.Restore();
		Bridge.SendAutomationError(Socket, RequestId, Why + TEXT(" Nothing was changed."), Code);
		return true;
	};
	for (const TPair<const TCHAR*, FString>& Line : Lines)
	{
		if (!XrWrite(PutBack, TEXT("DefaultEngine.ini"), Renderer, Line.Key, Line.Value, GEngineIni))
		{
			return Fail(FString::Printf(TEXT("%s could not be written to DefaultEngine.ini (read-only or locked?)."), Line.Key), TEXT("PERSIST_FAILED"));
			return true;
		}
		Note(Line.Key, Line.Value);
	}
	if (Payload->HasField(TEXT("startInVR")))
	{
		const FString Value = GetJsonBoolField(Payload, TEXT("startInVR")) ? TEXT("True") : TEXT("False");
		if (!XrWrite(PutBack, TEXT("DefaultGame.ini"), TEXT("/Script/EngineSettings.GeneralProjectSettings"), TEXT("bStartInVR"), Value, GGameIni))
		{
			return Fail(TEXT("bStartInVR could not be written to DefaultGame.ini (read-only or locked?)."), TEXT("PERSIST_FAILED"));
		}
		Note(TEXT("bStartInVR"), Value);
	}
	if (Payload->HasField(TEXT("enableOpenXR")))
	{
		const bool bOn = GetJsonBoolField(Payload, TEXT("enableOpenXR"));
		FText Why;
		PutBack.File(FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath()));
		PutBack.bProject = true;
		if (!IProjectManager::Get().SetPluginEnabled(TEXT("OpenXR"), bOn, Why) || !IProjectManager::Get().SaveCurrentProjectToDisk(Why))
		{
			return Fail(FString::Printf(TEXT("The OpenXR plugin could not be %s in the project: %s."), bOn ? TEXT("enabled") : TEXT("disabled"), *Why.ToString()), TEXT("PLUGIN_ENABLE_FAILED"));
		}
		Note(TEXT("OpenXR"), bOn ? TEXT("enabled") : TEXT("disabled"));
	}
	const FFacts Facts = XrRead(Payload);
	const TSharedPtr<FJsonObject> Result = Verify(Facts);
	Result->SetArrayField(TEXT("changed"), Changed);
	// Stereo, shading and anti-aliasing paths, Start in VR and a plugin take effect when the editor restarts.
	Result->SetBoolField(TEXT("restartRequired"), !Changed.IsEmpty());
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("XR settings written for %s (%d changed, restart to apply): %s."), *Facts.Platform, Changed.Num(),
		*Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpXr
