// Copyright (c) 2025 EngineWire Contributors
#pragma once

// The project's online services as the engine starts them: the Online Subsystem named by [OnlineSubsystem]
// DefaultPlatformService (falling back to Null when its plugin is off or [OnlineSubsystem<Name>] bEnabled is false),
// the Online Services named by [OnlineServices] DefaultServices, Epic Online Services' artifacts (product, sandbox,
// deployment, client and encryption key) and login flags, the EOSShared platform configs, and voice
// ([OnlineSubsystem] bHasVoiceEnabled, EOS voice through EOSVoiceChat and RTC). Sessions and matchmaking come from
// the subsystem chosen: Null finds sessions on the LAN only. The judge is pure; McpOnlineServicesState.cpp reads.

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpOnlineServices
{
struct FArtifact
{
	FString Name, ProductId, SandboxId, DeploymentId, ClientId, ClientSecret, EncryptionKey;
};

struct FFacts
{
	FString Service, ServicePlugin;
	bool bServicePlugin = false, bServicePluginExists = false, bServiceDisabled = false, bServiceLoaded = false;
	FString Services, ServicesPlugin;
	bool bServicesPlugin = false;
	bool bVoice = false, bVoicePlugin = false, bEosRtc = true;
	bool bUseEas = false, bUseConnect = false;
	FString DefaultArtifact;
	TArray<FArtifact> Artifacts;
	// EOSShared: the default named platform config and whether one (named or legacy [OnlineServices.EOS]) has a product.
	FString PlatformConfigName;
	bool bPlatformConfig = false;
	// Sections holding an EncryptionKey key, which BaseGame.ini's IniKeyDenylist strips from packaged builds.
	TArray<FString> DenylistedKeys;
	FString SteamAppId;
};

/** The subsystem's canonical name (eos -> EOS, null -> Null, steam -> Steam, others as given). */
FString CanonicalService(const FString& Name);

/** The plugin that provides an Online Subsystem, and the ones that may provide Online Services (Epic, Null). */
FString SubsystemPlugin(const FString& Service);
TArray<FString> ServicesPlugins(const FString& Services);

/** A key EOS takes: 64 hexadecimal characters. */
bool ValidEncryptionKey(const FString& Key);

TSharedPtr<FJsonObject> Verify(const FFacts& Facts);
FFacts ReadFacts();

/** Whether the project enables Plugin (on now, or enabled in the project file and on at the next start). */
bool PluginOn(const FString& Plugin);

bool HandleVerifyOnlineServices(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleConfigureOnlineServices(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpOnlineServices
