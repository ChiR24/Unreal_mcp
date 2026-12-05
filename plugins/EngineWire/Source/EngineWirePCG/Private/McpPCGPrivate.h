#pragma once

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "EngineWireSubsystem.h"
// The core helpers the handlers call, by their own headers (not the McpHelpers.h umbrella, whose includes need
// modules this pack does not link).
#include "Core/Routing/McpConsolidatedActionRouting.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetResolve.h"
#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Reflection/McpPropertyReflection.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Safety/McpSafeOperationsLevelSave.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#include <initializer_list>

#ifndef MCP_HAS_PCG
#define MCP_HAS_PCG 0
#endif

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "UObject/UnrealType.h"

#if MCP_HAS_PCG
#include "PCGCommon.h"
#include "PCGComponent.h"
#include "PCGEdge.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGSettings.h"
#include "PCGSubgraph.h"
#include "PCGWorldActor.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "Elements/PCGSpawnActor.h"
#include "Engine/StaticMesh.h"
#include "Helpers/PCGHelpers.h"
#include "MeshSelectors/PCGMeshSelectorWeighted.h"

namespace McpPCGHandlers
{
// manage_pcg: every action of the tool (McpPCGHandlers.cpp).
bool HandleManagePCGAction(UEngineWireSubsystem& Subsystem, const FString& RequestId, const FString& Action,
    const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
// The PCG settings class a node kind names ("surface_sampler", "add_surface_sampler", "add_landscape_data_node"), or null.
const TCHAR* FindPCGSettingsAlias(const FString& RawAlias);
bool IsPCGNodeCreationAction(const FString& SubAction);
bool TryGetPCGAssetPath(const TSharedPtr<FJsonObject>& Payload, std::initializer_list<const TCHAR*> DirectFields, FString& OutPath, FString& OutError);
// The TAsset at RawPath (normalized into OutPath); OutError names it as Label when it is missing or another type.
template <typename TAsset>
TAsset* LoadPCGAsset(const FString& RawPath, const TCHAR* Label, FString& OutPath, FString& OutError)
{
    const FNormalizedAssetPath Normalized = NormalizeAssetPath(RawPath);
    if (!Normalized.bIsValid)
    {
        OutError = Normalized.ErrorMessage;
        return nullptr;
    }
    OutPath = Normalized.Path;
    UObject* Loaded = McpLoadAsset(OutPath);
    TAsset* Asset = Cast<TAsset>(Loaded ? Loaded : StaticLoadObject(TAsset::StaticClass(), nullptr, *OutPath));
    if (!Asset)
    {
        OutError = FString::Printf(TEXT("Could not load %s at '%s'."), Label, *OutPath);
    }
    return Asset;
}
// The PCG graph at GraphPath, made when there is none (saved when bSave). Null with OutError and OutCode when another kind
// of asset holds the path (ASSET_TYPE_MISMATCH), a graph is there and bOverwrite is false (ASSET_ALREADY_EXISTS; with
// it the graph is handed back untouched), or the new graph could not be made or saved (CREATE_FAILED, SAVE_FAILED).
UPCGGraph* CreateOrReusePCGGraph(const FString& GraphPath, bool bOverwrite, bool bSave, bool& bOutCreated, bool& bOutSaved, FString& OutError,
                                 FString& OutCode);
TSharedPtr<FJsonObject> BuildGraphResult(UPCGGraph* Graph, const FString& GraphPath, bool bCreated, bool bSaved);
TSharedPtr<FJsonObject> BuildNodeResult(UPCGGraph* Graph, UPCGNode* Node, const FString& GraphPath);
UPCGNode* FindPCGNode(UPCGGraph* Graph, const FString& NodeId);
bool TryResolvePCGPinLabel(UPCGNode* Node, bool bOutputPin, const FString& RequestedPinLabel, FName& OutPinLabel, FString& OutError);
bool HasPCGEdge(const UPCGPin* SourcePin, const UPCGPin* TargetPin);
UClass* ResolvePCGSettingsClass(const FString& RawClassName);
bool ApplySettingsObject(UPCGSettings* Settings, const TSharedPtr<FJsonObject>& SettingsObject, FString& OutError, int32& OutAppliedCount);
bool ApplyStringSetting(UPCGSettings* Settings, const TCHAR* PropertyName, const FString& Value, FString& OutError);
// A Static Mesh Spawner spawning only the mesh at MeshPath, through a weighted selector (McpPCGSpawnerSettings.cpp).
bool ApplyStaticMeshSpawnerMeshPath(UPCGSettings* Settings, const FString& MeshPath, FString& OutError);
bool ApplyPCGConvenienceSettings(const FString& SubAction, UPCGSettings* Settings, const TSharedPtr<FJsonObject>& Payload, FString& OutError, int32& OutAppliedCount);
UPCGComponent* FindPCGComponent(UWorld* World, const FString& ActorName, const FString& ComponentName, AActor*& OutActor);
UPCGComponent* CreatePCGComponent(AActor* Actor, const FString& ComponentName);
bool SaveEditorWorldIfRequested(UWorld* World, bool bSave, bool& bOutSaved, FString& OutError);
// bNameIsTitle: nodeName and name may title the node (a create); an edit finds its node by nodeName instead.
void ApplyNodeMetadata(UPCGNode* Node, const TSharedPtr<FJsonObject>& Payload, bool bNameIsTitle = true);
bool SaveGraphIfRequested(UPCGGraph* Graph, bool bSave, bool& bOutSaved, FString& OutError);

bool HandleCreatePCGGraph(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bSave);
bool HandleCreatePCGSubgraph(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bSave);
bool HandleExecutePCGGraph(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bSave);
bool HandleSetPCGPartitionGridSize(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bSave);
bool HandleAddPCGNode(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bSave, UPCGGraph* Graph, const FString& GraphPath);
bool HandleConnectPCGPins(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bSave, UPCGGraph* Graph, const FString& GraphPath);
bool HandleSetPCGNodeSettings(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bSave, UPCGGraph* Graph, const FString& GraphPath);
}
#endif
