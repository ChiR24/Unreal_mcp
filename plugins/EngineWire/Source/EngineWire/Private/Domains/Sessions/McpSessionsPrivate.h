#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

#if __has_include("OnlineSubsystem.h")
#include "Interfaces/OnlineIdentityInterface.h"
#include "Interfaces/VoiceInterface.h"
#include "OnlineSubsystem.h"
#define MCP_HAS_ONLINE_SUBSYSTEM 1
#else
#define MCP_HAS_ONLINE_SUBSYSTEM 0
#endif

class FMcpBridgeWebSocket;
class UGameInstance;
class ULocalPlayer;
class UEngineWireSubsystem;

DECLARE_LOG_CATEGORY_EXTERN(LogMcpSessionsHandlers, Log, All);

namespace SessionsHelpers
{
UGameInstance* GetGameInstance();
ULocalPlayer* GetLocalPlayerByIndex(int32 PlayerIndex);
int32 GetLocalPlayerCount();
// The layout Players players (2, 3 or 4) get under the project's settings, in the name configure_split_screen takes.
FString SplitScreenLayoutName(int32 Players);
}

bool HandleConfigureSplitScreen(
    UEngineWireSubsystem* Subsystem,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAddLocalPlayer(
    UEngineWireSubsystem* Subsystem,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleRemoveLocalPlayer(
    UEngineWireSubsystem* Subsystem,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleHostLanServer(
    UEngineWireSubsystem* Subsystem,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket);
// Why the caller of this request, held to content paths, may not travel a Play world to TravelURL, the URL built for
// MapPath (MapName as the caller gave it); empty when it may, or is not held. The engine's travel also loads a map named
// by a file on disk or by a bare name it looks up in the registry, and joins a server at an address, so a held caller
// names its map by a package path inside its paths. The game mode is the class the URL's last game= option names,
// through the project's game mode aliases, and must be inside them or the engine's. The options are McpLanOptionRefusal's.
FString McpLanTravelRefusal(const FString& MapName, const FString& MapPath, const FString& TravelURL);
// The part of it that reads the travel options, for any travel of a held caller (a join as well): an option that has the
// engine load another map or package, record a replay or remove a player setting is refused by name.
FString McpLanOptionRefusal(const FString& TravelURL);
// Whether the engine reads a server to connect to from HostAndPort (no options). Without a host in it UEngine::Browse
// loads a map instead: FURL takes a name with no dot before the port for a protocol, and the port for a map's name.
bool McpLanNamesServer(const FString& HostAndPort);
// Whether MapPath, a package path, holds no map a held caller could host: nothing there, another kind of asset, or a
// redirector to a map elsewhere. The engine's travel ends the session's world before it finds that out, and then loads
// the project's default map. False for a caller that is not held; loads nothing.
bool McpLanMapMissing(const FString& MapPath);
bool HandleEnableVoiceChat(
    UEngineWireSubsystem* Subsystem,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleMutePlayer(
    UEngineWireSubsystem* Subsystem,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleGetSessionsInfo(
    UEngineWireSubsystem* Subsystem,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleConfigureLanPlay(
    UEngineWireSubsystem* Subsystem,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleJoinLanServer(
    UEngineWireSubsystem* Subsystem,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleConfigureSessionInterface(
    UEngineWireSubsystem* Subsystem,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleConfigureVoiceSettings(
    UEngineWireSubsystem* Subsystem,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket);
