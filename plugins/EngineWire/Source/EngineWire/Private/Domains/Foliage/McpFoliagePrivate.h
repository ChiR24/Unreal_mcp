#pragma once

#include "Dom/JsonObject.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "ActorPartition/ActorPartitionSubsystem.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "EditorAssetLibrary.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FoliageType.h"
#include "FoliageTypeObject.h"
#include "FoliageType_InstancedStaticMesh.h"
#include "InstancedFoliageActor.h"
#include "ProceduralFoliageComponent.h"
#include "ProceduralFoliageSpawner.h"
#include "ProceduralFoliageVolume.h"
#include "WorldPartition/WorldPartition.h"

namespace McpFoliageHandlers {
// build_environment's configure_foliage_* actions: the payload's settings written onto the foliage type asset it names.
bool McpConfigureFoliageType(const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FJsonObject> Resp,
                             FString &OutMessage, FString &OutErrorCode);
AInstancedFoliageActor* GetOrCreateFoliageActorForWorldSafe(UWorld* World, bool bCreateIfNone);

// Every foliage actor in World: each loaded level, and each World Partition cell, keeps its own. Reading or removing
// through the first one alone missed every instance a sublevel or another cell held.
inline TArray<AInstancedFoliageActor*> AllFoliageActors(UWorld* World)
{
    TArray<AInstancedFoliageActor*> Actors;
    if (World)
    {
        for (TActorIterator<AInstancedFoliageActor> It(World); It; ++It)
        {
            if (McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
            {
                Actors.Add(*It);
            }
        }
    }
    return Actors;
}

// The foliage type at InOutPath or, for a StaticMesh path, the /Game/Foliage/Auto_<mesh> type made from it (made
// once, then reused). Replies ASSET_NOT_FOUND and returns null when neither loads; InOutPath becomes the type's path.
// bMayCreate false (a read, a dry run): a mesh with no auto type yet gets a transient one, nothing saved.
ENGINEWIRE_API UFoliageType* ResolveFoliageTypeOrMesh(UEngineWireSubsystem& Bridge, const FString& RequestId,
                                       TSharedPtr<FMcpBridgeWebSocket> Socket, FString& InOutPath, bool bMayCreate = true);

// Foliage draws as instances: the editor gives the mesh's materials that usage while it draws them but never saves it,
// so a cooked game drew the default material. Set and saved by every write that makes a foliage type or places foliage;
// Out gets materialUsageSet and materialUsageMissing (McpMatUsage.h).
ENGINEWIRE_API void EnsureInstancedUsage(TConstArrayView<const UFoliageType*> Types, FJsonObject& Out);

// The editor world's foliage actor, created when missing; replies and returns null without one.
ENGINEWIRE_API AInstancedFoliageActor* RequireFoliageActor(UEngineWireSubsystem& Bridge, const FString& RequestId,
                                            TSharedPtr<FMcpBridgeWebSocket> Socket);

// Adds Instance of Type to IFA, registering the type on the actor first when it does not carry it yet.
inline void AddFoliageInstance(AInstancedFoliageActor* IFA, UFoliageType* Type, const FFoliageInstance& Instance)
{
    FFoliageInfo* Info = IFA->FindInfo(Type);
    if (!Info)
    {
        IFA->AddFoliageType(Type, &Info);
    }
    if (Info)
    {
        Info->AddInstance(Type, Instance, nullptr);
    }
}

// Names the foliage actor a paint, add or remove changed under affectedActors, which the receipt's changes[]
// reads: foliageActorPath alone (a query reports it too) left those receipts listing no change at all.
inline void SetFoliageActorChanged(const TSharedPtr<FJsonObject>& Resp, const AInstancedFoliageActor* IFA)
{
    TArray<TSharedPtr<FJsonValue>> Changed;
    Changed.Add(MakeShared<FJsonValueString>(IFA->GetName()));
    Resp->SetArrayField(TEXT("affectedActors"), Changed);
}

// foliageTypePath (or foliageType), sanitized; a bare name lives in /Game/Foliage. OutPath is empty when neither is
// given. False for an unsafe path, OutRequested holding the path given.
inline bool ResolveFoliageTypePath(const TSharedPtr<FJsonObject>& Payload, FString& OutPath, FString& OutRequested)
{
    OutRequested = GetJsonStringField(Payload, TEXT("foliageTypePath"), GetJsonStringField(Payload, TEXT("foliageType")));
    OutPath.Reset();
    if (OutRequested.IsEmpty()) return true;
    // Before the canonicalizer, which reads a slashless name as a content root of its own and refuses it.
    OutPath = SanitizeProjectRelativePath(OutRequested.Contains(TEXT("/")) ? OutRequested : TEXT("/Game/Foliage/") + OutRequested);
    // A bare name is rooted here at /Game/Foliage, past the request gate (which roots path keys at /Game): a
    // path-restricted caller is held to its prefixes on the path the name resolved to.
    return !OutPath.IsEmpty() && McpCapabilityPrincipal::ActiveRequestPermitsPath(OutPath);
}

// ResolveFoliageTypePath that replies SECURITY_VIOLATION and returns false for an unsafe path.
inline bool ReadFoliageTypePath(UEngineWireSubsystem& Bridge, const FString& RequestId,
                                TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload, FString& OutPath)
{
    FString Requested;
    if (ResolveFoliageTypePath(Payload, OutPath, Requested)) return true;
    Bridge.SendAutomationError(Socket, RequestId, McpPathRefusalMessage(TEXT("foliage type path"), Requested), TEXT("SECURITY_VIOLATION"));
    return false;
}
}
