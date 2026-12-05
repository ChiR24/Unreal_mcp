// Copyright (c) 2025 EngineWire Contributors
//
// The checks on a project's online services, from what was read. Secrets are reported as present or not, never shown.

#include "Services/McpOnlineServices.h"

#include "Algo/AllOf.h"
#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpOnlineServices
{
namespace
{
// The artifact EOS starts with: the one named DefaultArtifactName, else one with no name (UEOSSettings).
const FArtifact* Selected(const FFacts& Facts)
{
	const FArtifact* Named = Facts.Artifacts.FindByPredicate([&Facts](const FArtifact& Each) { return !Facts.DefaultArtifact.IsEmpty() && Each.Name == Facts.DefaultArtifact; });
	return Named ? Named : Facts.Artifacts.FindByPredicate([](const FArtifact& Each) { return Each.Name.IsEmpty(); });
}
} // namespace

FString CanonicalService(const FString& Name)
{
	for (const TCHAR* Known : {TEXT("EOS"), TEXT("Null"), TEXT("Steam"), TEXT("GooglePlay"), TEXT("Google"), TEXT("IOS"), TEXT("Apple"), TEXT("Amazon"), TEXT("Facebook"), TEXT("Tencent")})
	{
		if (Name.Equals(Known, ESearchCase::IgnoreCase))
		{
			return Known;
		}
	}
	return Name;
}

FString SubsystemPlugin(const FString& Service)
{
	return Service.IsEmpty() ? FString() : TEXT("OnlineSubsystem") + CanonicalService(Service);
}

TArray<FString> ServicesPlugins(const FString& Services)
{
	if (Services.Equals(TEXT("Epic"), ESearchCase::IgnoreCase))
	{
		return {TEXT("OnlineServicesEOS"), TEXT("OnlineServicesEOSGS")};
	}
	return Services.Equals(TEXT("Null"), ESearchCase::IgnoreCase) ? TArray<FString>{TEXT("OnlineServicesNull")} : TArray<FString>();
}

bool ValidEncryptionKey(const FString& Key)
{
	return Key.Len() == 64 && Algo::AllOf(Key, [](TCHAR Char) { return FChar::IsHexDigit(Char); });
}

TSharedPtr<FJsonObject> Verify(const FFacts& Facts)
{
	TArray<TSharedPtr<FJsonValue>> Problems, Notes;
	const bool bEos = Facts.Service == TEXT("EOS");
	const FArtifact* Artifact = bEos ? Selected(Facts) : nullptr;
	TArray<FString> Missing;
	if (Artifact)
	{
		for (const TPair<const TCHAR*, const FString*>& Field : {TPair<const TCHAR*, const FString*>{TEXT("ProductId"), &Artifact->ProductId}, {TEXT("SandboxId"), &Artifact->SandboxId},
			{TEXT("DeploymentId"), &Artifact->DeploymentId}, {TEXT("ClientId"), &Artifact->ClientId}, {TEXT("ClientSecret"), &Artifact->ClientSecret}})
		{
			if (Field.Value->IsEmpty())
			{
				Missing.Add(Field.Key);
			}
		}
	}

	McpFindings::Finding(Problems, TEXT("service_plugin_missing"), !Facts.Service.IsEmpty() && !Facts.bServicePlugin ? 1 : 0,
		FString::Printf(TEXT("DefaultPlatformService is %s but its plugin (%s) is %s: the engine falls back to the Null subsystem, with LAN sessions only and no accounts."),
			*Facts.Service, *Facts.ServicePlugin, Facts.bServicePluginExists ? TEXT("not enabled") : TEXT("not in this engine")), {Facts.ServicePlugin});
	McpFindings::Finding(Problems, TEXT("service_disabled"), Facts.bServiceDisabled ? 1 : 0,
		FString::Printf(TEXT("[OnlineSubsystem%s] bEnabled is false: the subsystem never starts and the engine falls back to Null."), *Facts.Service));
	McpFindings::Finding(Problems, TEXT("eos_login_not_configured"), bEos && !Facts.bUseEas && !Facts.bUseConnect ? 1 : 0,
		TEXT("EOS has neither bUseEAS nor bUseEOSConnect on: every login fails with 'Not configured'. Turn on EOS Connect (bUseEOSConnect), and EAS for Epic accounts."));
	McpFindings::Finding(Problems, TEXT("eos_artifact_missing"), bEos && !Artifact ? 1 : 0,
		FString::Printf(TEXT("EOS has no artifact named DefaultArtifactName ('%s') and none without a name: the platform is not created, so nothing online works."), *Facts.DefaultArtifact));
	McpFindings::Finding(Problems, TEXT("eos_artifact_incomplete"), Missing.Num(),
		TEXT("The EOS artifact in use lacks fields the platform needs: creating it fails."), Missing);
	McpFindings::Finding(Problems, TEXT("eos_encryption_key_invalid"), Artifact && !Artifact->EncryptionKey.IsEmpty() && !ValidEncryptionKey(Artifact->EncryptionKey) ? 1 : 0,
		TEXT("The artifact's ClientEncryptionKey is not 64 hexadecimal characters: the engine drops it, and Player and Title Data Storage cannot encrypt."));
	McpFindings::Finding(Problems, TEXT("denylisted_encryption_key"), Facts.DenylistedKeys.Num(),
		TEXT("An EncryptionKey key in these sections is stripped from packaged builds (BaseGame.ini IniKeyDenylist=EncryptionKey): it works in the editor and is gone when shipped. Rename it ClientEncryptionKey."),
		Facts.DenylistedKeys);
	McpFindings::Finding(Problems, TEXT("services_plugin_missing"), !Facts.Services.IsEmpty() && !Facts.ServicesPlugin.IsEmpty() && !Facts.bServicesPlugin ? 1 : 0,
		FString::Printf(TEXT("[OnlineServices] DefaultServices is %s but %s is not enabled: Online Services finds no implementation."), *Facts.Services, *Facts.ServicesPlugin));
	McpFindings::Finding(Problems, TEXT("eos_platform_missing"), Facts.Services.Equals(TEXT("Epic"), ESearchCase::IgnoreCase) && !Facts.bPlatformConfig ? 1 : 0,
		TEXT("Online Services are Epic but no EOS platform config has a ProductId ([EOSSDK] DefaultPlatformConfigName naming an [EOSSDK.Platform.<name>] section): the services cannot start."));
	McpFindings::Finding(Problems, TEXT("voice_unavailable"), Facts.bVoice && bEos && (!Facts.bVoicePlugin || !Facts.bEosRtc) ? 1 : 0,
		FString::Printf(TEXT("Voice is on (bHasVoiceEnabled) with EOS, but %s: there is no voice chat."), !Facts.bVoicePlugin ? TEXT("the EOSVoiceChat plugin is not enabled") : TEXT("EOS RTC is off (bUseEOSRTC)")));

	McpFindings::Finding(Notes, TEXT("null_service"), Facts.Service.IsEmpty() || Facts.Service == TEXT("Null") ? 1 : 0,
		TEXT("The Null subsystem: sessions are found on the LAN only, with no accounts, friends, online matchmaking or voice service."));
	McpFindings::Finding(Notes, TEXT("service_not_loaded"), !Facts.Service.IsEmpty() && Facts.bServicePlugin && !Facts.bServiceLoaded ? 1 : 0,
		FString::Printf(TEXT("%s is enabled for the project but not running in this editor: restart the editor to start it."), *Facts.ServicePlugin));
	const bool bDisagree = !Facts.Services.IsEmpty() && !Facts.Service.IsEmpty() && (Facts.Services.Equals(TEXT("Epic"), ESearchCase::IgnoreCase) != bEos);
	McpFindings::Finding(Notes, TEXT("services_disagree"), bDisagree ? 1 : 0,
		FString::Printf(TEXT("The Online Subsystem (%s) and Online Services (%s) name different backends: code on each sees a different service."), *Facts.Service, *Facts.Services));
	McpFindings::Finding(Notes, TEXT("steam_test_app"), Facts.SteamAppId == TEXT("480") ? 1 : 0,
		TEXT("SteamDevAppId is 480 (Valve's Spacewar test app): fine for testing, not for release."));

	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetStringField(TEXT("service"), Facts.Service.IsEmpty() ? TEXT("Null") : Facts.Service);
	Out->SetBoolField(TEXT("servicePlugin"), Facts.bServicePlugin);
	Out->SetBoolField(TEXT("serviceRunning"), Facts.bServiceLoaded);
	Out->SetStringField(TEXT("onlineServices"), Facts.Services);
	Out->SetBoolField(TEXT("voice"), Facts.bVoice);
	if (bEos)
	{
		const TSharedPtr<FJsonObject> Eos = MakeShared<FJsonObject>();
		Eos->SetStringField(TEXT("artifact"), Artifact ? Artifact->Name : FString());
		Eos->SetNumberField(TEXT("artifacts"), Facts.Artifacts.Num());
		Eos->SetBoolField(TEXT("clientSecret"), Artifact && !Artifact->ClientSecret.IsEmpty());
		// Whether it is set, as clientSecret is (a malformed key is its own problem, eos_encryption_key_invalid).
		Eos->SetBoolField(TEXT("encryptionKey"), Artifact && !Artifact->EncryptionKey.IsEmpty());
		Eos->SetBoolField(TEXT("eas"), Facts.bUseEas);
		Eos->SetBoolField(TEXT("connect"), Facts.bUseConnect);
		Eos->SetBoolField(TEXT("voicePlugin"), Facts.bVoicePlugin);
		Out->SetObjectField(TEXT("eos"), Eos);
	}
	return Out;
}
} // namespace McpOnlineServices
