// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// manage_character audit_metahuman (T006): a character's parts (a MetaHuman Blueprint's components, or any actor
// Blueprint or placed actor with skeletal meshes and grooms) read as plain data and judged. dna: a face (a mesh whose
// skeleton has FACIAL_ joints) without its DNA asset user data or post-process Anim Blueprint, so RigLogic has nothing
// to drive it; skin_lod: LOD screen sizes that do not fall, a lower LOD with more triangles than the one above, vertices
// with no skin weight, more bone influences than a platform skins (a note), parts with differing LOD counts and no LOD
// Sync component to keep them together; groom: a groom component with no groom, a groom on a skeletal mesh with no
// binding, or a binding made for another groom or another mesh.
namespace McpMetaHumanAudit
{
constexpr int32 MaxPlatformInfluences = 8;

struct FLod
{
    double ScreenSize = 0.0;
    int32 Triangles = 0;
    int32 MaxInfluences = 0;
    int32 Unweighted = 0; // vertices whose weights sum to nothing
};

struct FMesh
{
    FString Component;
    FString Mesh;
    TArray<FLod> Lods;
    bool bFace = false;
    bool bDna = false;
    bool bPostProcess = false;
};

struct FGroom
{
    FString Component;
    FString Groom;          // empty: none
    bool bBinding = false;
    FString BindingGroom;   // the groom the binding was made for
    FString BindingTarget;  // the skeletal mesh the binding was made for
    FString ParentMesh;     // the skeletal mesh the component is attached to; empty: not on one
};

struct FCharacter
{
    TArray<FMesh> Meshes;
    TArray<FGroom> Grooms;
    bool bLodSync = false;
};

struct FIssue
{
    FString Check;
    FString Kind;
    FString Subject;
    FString Detail;
    bool bDefect = true;
};

/** The findings, judged by rule set metahuman (engine E5, Resources/Rules/metahuman.dl); none, with OutError, when it
 *  does not load. */
TArray<FIssue> Audit(const FCharacter& Character, FString* OutError = nullptr);

bool Handle(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpMetaHumanAudit
