// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence verify_ndisplay_config: the config and the root actor's components, from a config asset or from a
// root actor placed in the level (whose instance may differ from its asset), handed to Verify.

#include "NDisplay/McpNDisplay.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"

#if MCP_HAS_NDISPLAY
#include "Blueprints/DisplayClusterBlueprint.h"
#include "DisplayClusterRootActor.h"
#include "Editor.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#endif

namespace McpNDisplay
{
#if MCP_HAS_NDISPLAY
// The root actor's components by name: a Blueprint's own and inherited construction script components and the native
// ones of its class (the default view point), or a placed actor's components.
TMap<FString, const UActorComponent*> ComponentsOf(const UDisplayClusterBlueprint* Blueprint, const ADisplayClusterRootActor* Actor)
{
	TMap<FString, const UActorComponent*> Out;
	TInlineComponentArray<UActorComponent*> Native;
	const AActor* Source = Actor ? Actor : Blueprint && Blueprint->GeneratedClass ? Cast<AActor>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr;
	if (Source)
	{
		Source->GetComponents(Native);
	}
	for (const UActorComponent* Component : Native)
	{
		Out.Add(Component->GetName(), Component);
	}
	for (UClass* Class = Blueprint && !Actor ? Blueprint->GeneratedClass.Get() : nullptr; Class; Class = Class->GetSuperClass())
	{
		const UBlueprint* Owner = Cast<UBlueprint>(Class->ClassGeneratedBy);
		for (const USCS_Node* Node : Owner && Owner->SimpleConstructionScript ? Owner->SimpleConstructionScript->GetAllNodes() : TArray<USCS_Node*>())
		{
			if (Node && Node->ComponentTemplate)
			{
				Out.Add(Node->GetVariableName().ToString(), Node->ComponentTemplate);
			}
		}
	}
	return Out;
}

bool HandleVerifyNDisplayConfig(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString Path = GetJsonStringField(Payload, TEXT("assetPath"));
	const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
	UWorld* World = GEditor ? (McpHandlerUtils::IsPlaySessionRunning() ? McpHandlerUtils::GetPlayWorld() : McpHandlerUtils::GetEditorWorld()) : nullptr;
	const ADisplayClusterRootActor* Actor = ActorName.IsEmpty() ? nullptr : Cast<ADisplayClusterRootActor>(FindActorByNameInWorldForMcp(World, ActorName, false));
	UDisplayClusterBlueprint* Blueprint = Path.IsEmpty() ? nullptr : Cast<UDisplayClusterBlueprint>(McpHandlerUtils::ResolveObjectFromPath(Path));
	const UDisplayClusterConfigurationData* Config = Actor ? Actor->GetConfigData() : Blueprint ? Blueprint->GetOrLoadConfig() : nullptr;
	if (!Config)
	{
		Bridge.SendAutomationError(Socket, RequestId, ActorName.IsEmpty() ? FString::Printf(TEXT("'%s' is not an nDisplay config."), *Path)
			: FString::Printf(TEXT("No nDisplay root actor '%s' in the level."), *ActorName), ActorName.IsEmpty() ? TEXT("ASSET_NOT_FOUND") : TEXT("NOT_FOUND"));
		return true;
	}
	const TSharedPtr<FJsonObject> Result = Verify(*Config, ComponentsOf(Blueprint, Actor), Actor ? Actor->GetActorLabel() : Blueprint->GetPathName());
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s: %d nodes, %d viewports; %s."), *Result->GetStringField(TEXT("config")),
		static_cast<int32>(Result->GetNumberField(TEXT("nodes"))), static_cast<int32>(Result->GetNumberField(TEXT("viewports"))), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
#else
bool HandleVerifyNDisplayConfig(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine's nDisplay plugin lacks the API EngineWire's nDisplay bridge is written against (configuration data created from code), so nothing of it was linked: use a newer engine."), TEXT("ENGINE_VERSION_UNSUPPORTED"));
	return true;
}
#endif
} // namespace McpNDisplay
