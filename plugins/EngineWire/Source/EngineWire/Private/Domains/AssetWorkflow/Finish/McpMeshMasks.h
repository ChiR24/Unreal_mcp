// McpMeshMasks.h: masks that a material reads from a mesh's vertex colours: how open a place is to its surroundings, how much
// of an edge or a crack it is, how high it stands. Paint worn off at the edges and dirt in the cracks is what tells a made thing
// from a lump of clay, and neither needs a texture.
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UStaticMesh;
namespace UE::Geometry
{
class FDynamicMesh3;
}

namespace McpMeshMasks
{
struct FSettings
{
    int32 Rays = 32;             // a vertex sends out to see what shuts it in; fewer on a very dense mesh
    double Distance = 0.0;       // how far that can be, cm; 0: 15 % of the bounds' diagonal
    bool bFades = false;         // what is far shuts in less than what is near, down to nothing at Distance; else all of it alike
    double CurvatureScale = 1.0; // at 1 a fold of a quarter turn is a full edge or crack
    int32 Blur = 1;              // rounds of averaging with the neighbours
    double Reach = 0.0;          // cm; above 0 an edge is what the surface turns within this distance, not at one fold (most rims are rounded), and it
                                 // fades out over twice that
};

struct FBaked
{
    TArray<FVector4f> Colors; // by vertex id; white has no effect, but for the height
    FVector4f Mean = FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
    int32 Rays = 0;           // as they were in the end, as is Distance
    double Distance = 0.0;
    double CoarseShare = 0.0; // of the surface, in triangles longer than Distance
};

/** R: 1 open, 0 shut in. G: 1 - convex edge (a rim). B: 1 - concave crack. A: 0 at the bottom of the bounds, 1 at the top. */
FBaked Bake(const UE::Geometry::FDynamicMesh3& Mesh, const FSettings& Settings);

/** Colors as the mesh's vertex colours, one to a vertex. */
void Put(UE::Geometry::FDynamicMesh3& Mesh, const TArray<FVector4f>& Colors);

/** Halves the longest edge there is until none is longer than Longest or the mesh has MaxTriangles. The surface stays where it
 *  is. A large flat face has corners only, which lie at its edges: unsplit, all of it reads as worn. */
int32 SplitLong(UE::Geometry::FDynamicMesh3& Mesh, double Longest, int32 MaxTriangles);

/** Halves, down to Shortest, the edges in whose middle a mask is not what its two ends give together: beside a rim, in a crack and
 *  where a shadow ends. A flat, open face stays as coarse as it was. */
int32 SplitToMasks(UE::Geometry::FDynamicMesh3& Mesh, FSettings Settings, double Shortest, int32 MaxTriangles);

/** What a bake into an asset came to. */
struct FAssetBake
{
    FBaked Baked;
    int32 TrianglesBefore = 0;
    int32 Triangles = 0;
    int32 Stored = 0; // triangles of the source as the asset holds it now
};

/** Splits and bakes the source of Mesh's LOD 0 in place, its slots, normals and UVs kept; the caller builds and saves it.
 *  Finest is the length SplitToMasks goes down to, 0: a fortieth of the bounds' diagonal; below 0 nothing is split. Out's mean is
 *  over the surface. Why it could not be done, or nothing. */
FString BakeInto(UStaticMesh& Mesh, const FSettings& Settings, double Finest, int32 MaxTriangles, bool bOverColors, FAssetBake& Out);

/** What another action does to a mesh before its bake, told in Row; why it cannot, with OutCode and the mesh as it was. */
using FDress = TFunction<FString(UStaticMesh& Mesh, FJsonObject& Row, FString& OutCode)>;

/** Bakes, builds and saves the payload's assetPath and assetPaths, a few each second, and answers with Did. With Dress each mesh is
 *  dressed first, and one that was baked before keeps its masks. */
ENGINEWIRE_API bool BakeMeshes(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                               TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Action, const FString& Did, FDress Dress = nullptr);
} // namespace McpMeshMasks
