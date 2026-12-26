#pragma once

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "EngineWireSubsystem.h"
#include "Misc/EngineVersionComparison.h"
#include "McpSpatialCore.h"


#include "Components/DynamicMeshComponent.h"
#include "Components/SplineComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMeshActor.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "Misc/PackageName.h"
#include "Subsystems/EditorActorSubsystem.h"
#include "UDynamicMesh.h"

#if MCP_HAS_GEOMETRY_CORE_BOUNDARY_LOOPS
#include "MeshBoundaryLoops.h"
#include "EdgeLoop.h"
#endif

// GeometryScripting is linked only when Build.cs finds it, and it is Experimental (so left out) in some
// packages; its headers are then off the include path and the whole domain compiles out.
#if MCP_HAS_GEOMETRY_SCRIPT_SELECTION && __has_include("GeometryScript/MeshPrimitiveFunctions.h")
#define MCP_HAS_FULL_GEOMETRY_SCRIPT 1
#else
#define MCP_HAS_FULL_GEOMETRY_SCRIPT 0
#endif

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#if __has_include("GeometryScript/GeometryScriptTypes.h")
#include "GeometryScript/GeometryScriptTypes.h"
#else
#include "GeometryScriptTypes.h"
#endif

#include "GeometryScript/CreateNewAssetUtilityFunctions.h"
#include "GeometryScript/MeshAssetFunctions.h"
#include "GeometryScript/MeshBasicEditFunctions.h"
#include "GeometryScript/MeshBooleanFunctions.h"
#if MCP_HAS_GEOMETRY_SCRIPT_COLLISION
#include "GeometryScript/CollisionFunctions.h"
#endif
#include "GeometryScript/MeshDeformFunctions.h"
#include "GeometryScript/MeshModelingFunctions.h"
#include "GeometryScript/MeshNormalsFunctions.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "GeometryScript/MeshQueryFunctions.h"
#include "GeometryScript/MeshRemeshFunctions.h"
#include "GeometryScript/MeshRepairFunctions.h"
#include "GeometryScript/MeshSimplifyFunctions.h"
#include "GeometryScript/MeshSubdivideFunctions.h"
#include "GeometryScript/MeshTransformFunctions.h"
#include "GeometryScript/MeshUVFunctions.h"

// The asset functions' Outcome out-parameter: a TEnumAsByte where their header declares one, else the plain enum.
#if MCP_HAS_GEOMETRY_SCRIPT_OUTCOME_AS_BYTE
using FMcpGeometryScriptOutcome = TEnumAsByte<EGeometryScriptOutcomePins>;
#else
using FMcpGeometryScriptOutcome = EGeometryScriptOutcomePins;
#endif
#endif

DECLARE_LOG_CATEGORY_EXTERN(LogMcpGeometryHandlers, Log, All);

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
struct FGeometryScriptMeshSelection; // global type (GeometryScript/GeometryScriptSelectionTypes.h), declared outside the namespace
class UMaterialInterface;

namespace McpGeometryHandlers
{
inline constexpr int32 MAX_SEGMENTS = 256;
inline constexpr double MAX_DIMENSION = 100000.0;
inline constexpr double MIN_DIMENSION = 0.01;
inline constexpr int32 MAX_TRIANGLES_PER_DYNAMIC_MESH = 500000;
inline constexpr int32 MAX_SUBDIVIDE_ITERATIONS = 6;
// The highest material id (static-mesh slot) set_material_id and append_polygons accept; the bake makes max id + 1 slots.
inline constexpr int32 MAX_MATERIAL_ID = 255;

FTransform ReadTransformFromPayload(const TSharedPtr<FJsonObject>& Payload);
// A DynamicMeshActor holding DynMesh, placed, scaled and labelled, its component active; null when the spawn fails.
AActor* SpawnDynamicMeshActorWithMesh(const FTransform& Transform, const FString& Name, UDynamicMesh* DynMesh);
// Spawn DynMesh as a DynamicMeshActor at the payload's transform, named its name (DefaultName when it gives none); on
// failure frees DynMesh, sends SPAWN_FAILED and returns nullptr. On success OutResult carries {name, class}.
AActor* SpawnPrimitiveOrReply(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
                              const TSharedPtr<FJsonObject>& Payload, const TCHAR* DefaultName, UDynamicMesh* DynMesh,
                              TSharedPtr<FJsonObject>& OutResult);
// Replies with the error and returns false when memory is short or the op would exceed the triangle cap.
bool GuardMeshBudget(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, int64 EstimatedTriangles, const TCHAR* OpName);
// The triangles the engine's grid box (AppendBox, AppendSphereBox) makes from three segment counts: each, at least 2,
// is the vertices along an edge (FGridBoxMeshGenerator), so a side of a x b quads is 2ab triangles, a = count - 1.
inline int64 GridBoxTriangles(int32 X, int32 Y, int32 Z)
{
	const int64 A = FMath::Max(2, X) - 1, B = FMath::Max(2, Y) - 1, C = FMath::Max(2, Z) - 1;
	return 4 * (A * B + B * C + C * A);
}
// The mesh's UV overlay for Channel, with attributes enabled and layers added up to it. A channel outside 0 to 7 is
// answered INVALID_ARGUMENT and returns null: each layer is an overlay sized to the mesh, so a six-digit channel ran
// the editor out of memory.
UE::Geometry::FDynamicMeshUVOverlay* EnsureUvLayerOrReply(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
                                                          UDynamicMesh* Mesh, int32 Channel);
// The mesh's existing UV overlay for Channel, for edits that move UVs already there. A channel outside 0 to 7 is
// answered INVALID_ARGUMENT and one the mesh lacks UV_CHANNEL_MISSING (with how many it has); both return null.
UE::Geometry::FDynamicMeshUVOverlay* ExistingUvLayerOrReply(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
                                                            UDynamicMesh* Mesh, int32 Channel);
// Moves every vertex to Move(position) in one mesh edit; returns how many moved.
int32 DeformVertices(UDynamicMesh* Mesh, TFunctionRef<FVector(const FVector&)> Move);
void RecomputeMeshNormals(UDynamicMesh* Mesh, const FGeometryScriptCalculateNormalsOptions& Options = FGeometryScriptCalculateNormalsOptions());
// Whether a triangle of the mesh has no normals (append_triangle gives none): only such a mesh is baked into an asset that
// computes its normals at every build. Always computed, the asset lost what the actor shows: an imported part's own
// normals, weighted ones from recalculate_normals, a leaf card's that point up. What moves vertices refreshes them.
bool LacksNormals(const UDynamicMesh* Mesh);
// Optional triangleIndices or region -> mesh selection; false after replying INVALID_SELECTION on bad
// ids, INVALID_REGION on a malformed region and REGION_EMPTY when it matches nothing. OutTriangleIds, when given,
// receives the selected ids (unique) and stays untouched when nothing was selected.
bool ReadTriangleSelection(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, UDynamicMesh* Mesh, const TSharedPtr<FJsonObject>& Payload, FGeometryScriptMeshSelection& OutSelection, bool& bOutHasSelection, TArray<int32>* OutTriangleIds = nullptr);
// The triangles a payload `region` object picks: a box the centroids lie in, a facing direction, polygroup ids and
// material ids, ANDed. False, with OutError and OutCode, when the region is malformed or matches nothing.
bool ResolveRegionTriangles(UDynamicMesh* Mesh, const TSharedPtr<FJsonObject>& Region, TArray<int32>& OutTriangles, FString& OutError, FString& OutCode);
// What a face operator will touch, for its reply: the selected triangles, else every triangle of the mesh.
int32 SelectedTriangleCount(UDynamicMesh* Mesh, const FGeometryScriptMeshSelection& Selection, bool bHasSelection);
// Whether the selected triangles (else the whole mesh) have an edge on their outline: an open edge, or one shared
// with a triangle left out. A closed selection has no outline for an inset or outset to work from.
bool SelectionHasBoundary(UDynamicMesh* Mesh, const FGeometryScriptMeshSelection& Selection, bool bHasSelection);
// append_polygons input once validated: the new points, each face's corner indices, the optional per-face polygroup
// and material ids (empty when not given), and the triangles the faces came to with the face each one belongs to.
struct FAppendPolygonsInput
{
    TArray<FVector3d> Vertices;
    TArray<TArray<int32>> Faces;
    TArray<int32> FaceGroups;
    TArray<int32> FaceMaterials;
    TArray<UE::Geometry::FIndex3i> Triangles;
    TArray<int32> TriangleFace;
    int32 BoxCount = 0;  // append_cuboids: boxes laid out once repeats are unrolled
    int32 TubeCount = 0; // append_tubes: tubes laid out once repeats are unrolled
    // FaceGroups are keys, not ids: faces with one key share a polygroup allocated when they are appended, so the
    // groups cannot merge with ones the mesh already has.
    bool bFreshGroups = false;
};
// False, with OutError naming the face at fault, when the payload's vertices and faces cannot be appended as a clean cage.
bool ParseAppendPolygonsInput(const TSharedPtr<FJsonObject>& Payload, FAppendPolygonsInput& OutInput, FString& OutError);
// The same input from append_cuboids' boxes and append_loft's sections (McpGeometryAppendShapes.cpp), and from
// append_tubes' tubes (McpGeometryAppendTubes.cpp).
bool ParseAppendBoxesInput(const TSharedPtr<FJsonObject>& Payload, FAppendPolygonsInput& OutInput, FString& OutError);
bool ParseAppendLoftInput(const TSharedPtr<FJsonObject>& Payload, FAppendPolygonsInput& OutInput, FString& OutError);
bool ParseAppendTubesInput(const TSharedPtr<FJsonObject>& Payload, FAppendPolygonsInput& OutInput, FString& OutError);
// An {x, y, z} of finite numbers, and a whole number in [Min, Max] when the field is present (else Default): the
// readers the shape builders share.
bool ReadPointValue(const TSharedPtr<FJsonValue>& Value, FVector3d& Out);
bool ReadCount(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, int32 Default, int32 Min, int32 Max, int32& Out);
// Triangulates the faces of an input built in code and checks it is a clean cage, as ParseAppendPolygonsInput does.
bool FinishAppendPolygonsInput(FAppendPolygonsInput& Input, FString& OutError);
// The input's points and triangles appended to EditMesh, each face's triangles in their own polygroup (or FaceGroups),
// with FaceMaterials when given and a normal overlay set; false, naming the face, when the mesh refuses a triangle.
bool AppendPolygonFaces(UE::Geometry::FDynamicMesh3& EditMesh, const FAppendPolygonsInput& Input, int32& OutVerticesAdded, FString& OutError);
// create_primitive roof (Roof/McpGeometryRoof.cpp): a hip roof over a footprint, from its straight skeleton.
bool HandleCreateRoof(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
// A part laid out count x rows x layers times (append_cuboids' boxes, append_mesh's placements): copy k is moved by
// At(k), counted along count, then rows, then layers.
struct FMcpRepeatGrid
{
    int32 Count = 1;
    int32 Rows = 1;
    int32 Layers = 1;
    FVector3d Offset = FVector3d::ZeroVector;
    FVector3d RowOffset = FVector3d::ZeroVector;
    FVector3d LayerOffset = FVector3d::ZeroVector;
    int64 Num() const { return static_cast<int64>(Count) * Rows * Layers; }
    FVector3d At(int32 Copy) const { return Offset * (Copy % Count) + RowOffset * ((Copy / Count) % Rows) + LayerOffset * (Copy / (Count * Rows)); }
};
// Owner's optional repeat object {count, offset, rows, rowOffset, layers, layerOffset}; false when it is malformed.
bool ReadRepeatGrid(const TSharedPtr<FJsonObject>& Owner, FMcpRepeatGrid& Out);
// Every material id the mesh's triangles carry, ascending (0 for a mesh without ids), for a reply's materialIdsInUse.
TArray<TSharedPtr<FJsonValue>> MaterialIdsInUseJson(UDynamicMesh* Mesh);
// Face operators take distance, or amount as the documented spelling.
double FaceOpDistance(const TSharedPtr<FJsonObject>& Payload, double Default);
int32 ClampSegments(int32 Value, int32 Default = 1);
// Where a baked static mesh goes: outputPath (a folder gets DefaultName appended),
// else /Game/GeneratedMeshes/DefaultName. False, with OutError and OutCode, for an unsafe
// path (INVALID_PATH) or one an asset other than a static mesh holds (ASSET_EXISTS); a static
// mesh there is replaced by the bake.
bool ResolveConversionAssetPath(const TSharedPtr<FJsonObject>& Payload, const FString& DefaultName,
                                FString& OutAssetPath, FString& OutError, FString& OutCode);
// What a bake gives its asset (see GeometryConversionSlots.cpp): the slot count a mesh needs (highest material id + 1),
// the payload `materials` loaded for those slots (false, with OutError, for a path that is unsafe or is no material),
// the materials put into the asset's slots, and its collision: box, complex or none.
int32 ConversionSlotCount(UDynamicMesh* Mesh);
bool LoadConversionMaterials(const TSharedPtr<FJsonObject>& Payload, int32 SlotCount, TArray<UMaterialInterface*>& OutMaterials, FString& OutError);
void ApplyConversionMaterials(UStaticMesh* Mesh, const TArray<UMaterialInterface*>& Materials, int32 SlotCount);
void ApplyConversionCollision(UStaticMesh* Mesh, const FString& Mode);
// create_primitive declares numSides/radialSegments/numRings/heightSegments;
// the shape handlers read older undeclared names (segments, subdivisions,
// radialSteps...) that the gateway rejects, so every rounded primitive came
// out at its default tessellation. First name present wins: declared first.
int32 DeclaredSegments(const TSharedPtr<FJsonObject>& Payload, std::initializer_list<const TCHAR*> Names, int32 Default);
double ClampDimension(double Value, double Default = 100.0);
// The named actor's spline; null after replying with the error when it has none.
USplineComponent* ResolveGeometrySpline(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& SplineActorName);
struct FMcpGeometryTarget
{
	ADynamicMeshActor* Actor = nullptr;
	UDynamicMeshComponent* Component = nullptr;
	UDynamicMesh* Mesh = nullptr;
};
// The named actor's dynamic mesh; unset after replying with the error when it cannot be resolved.
TOptional<FMcpGeometryTarget> ResolveGeometryTarget(UEngineWireSubsystem* Self, const FString& RequestId, const FString& ActorName, TSharedPtr<FMcpBridgeWebSocket> Socket);
// One undo step for a geometry request that edits the placed dynamic mesh actorName names. UDynamicMesh keeps its mesh
// out of transactions, so the editor's modeling tools record an FMeshReplacementChange of the mesh before and after; this
// does the same around the request, and records nothing when the mesh did not change (reads, refusals).
class FMcpGeometryUndoScope
{
public:
	explicit FMcpGeometryUndoScope(const TSharedPtr<FJsonObject>& Payload);
	~FMcpGeometryUndoScope();
private:
	TWeakObjectPtr<UDynamicMeshComponent> Component;
	TSharedPtr<const UE::Geometry::FDynamicMesh3, ESPMode::ThreadSafe> Before;
	// Open from before the handler runs until the change is stored, so the reply, held while it is open, is described
	// from the buffer. Only when there is a mesh to watch.
	TUniquePtr<FMcpScopedEditorTransaction> Transaction;
};
UTexture2D* ResolveGeometryTexture(const FString& TexturePath, FString& OutResolvedPath);
// A texture's source mip 0, read once for many luminance samples: copying the whole mip for every sample made a
// 16000-vertex displacement over a 1024 x 1024 texture copy 64 GB. Reads BGRA8 and G8 sources; any other samples nothing.
class FMcpLuminanceSampler
{
public:
	explicit FMcpLuminanceSampler(UTexture2D* Texture);
	// The luminance (0 to 1) of the pixel nearest U, V (each clamped to 0-1); false for a source it cannot read.
	bool Sample(double U, double V, double& OutLuminance) const;
private:
	TArray64<uint8> MipData;
	int32 Width = 0;
	int32 Height = 0;
	int32 BytesPerPixel = 0; // 4 for BGRA8, 1 for G8, 0 when the source cannot be read
};
// The payload `axis` (X/Y/Z) as a unit vector or 0/1/2 index; Default when absent or unknown.
FVector AxisVectorFromPayload(const TSharedPtr<FJsonObject>& Payload, const FVector& Default = FVector::UpVector);
int32 AxisIndexFromPayload(const TSharedPtr<FJsonObject>& Payload, int32 Default = 2);
// Scales a mesh about the origin.
void ScaleMesh(UDynamicMesh* Mesh, const FVector& Scale);
bool HandleBooleanOperation(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, McpSpatial::EBoolOp BoolOp, const FString& OpName);
bool HandleInsetOutset(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bInset);
bool HandleCreateBox(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCreateSphere(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCreateCylinder(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCreateCone(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCreateCapsule(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCreateTorus(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bArch = false);
bool HandleCreatePlane(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCreateDisc(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bRing = false);
bool HandleBooleanUnion(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleBooleanSubtract(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleBooleanIntersection(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleGetMeshInfo(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleRecalculateNormals(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleFlipNormals(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSimplifyMesh(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSubdivide(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
// scheme catmull_clark, loop or bilinear through the engine's FSubdividePoly; replies, and returns true, either way.
bool SubdivideByScheme(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FMcpGeometryTarget& Target, const FString& ActorName, const FString& Scheme, int32 Level);
bool HandleAutoUV(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleConvertToStaticMesh(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bNanite = false);
// split_mesh: one static mesh asset per connected part or material slot of a static mesh (Support/...GeometrySplitMesh.cpp).
bool HandleSplitMesh(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCreateStairs(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCreateSpiralStairs(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleExtrude(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleBevel(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleOffsetFaces(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleShell(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleBend(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleTwist(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleTaper(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleNoiseDeform(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSmooth(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleWeldVertices(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bMerge = false);
bool HandleFillHoles(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleRemoveDegenerates(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleRemeshUniform(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleRemeshVoxel(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleMorphology(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleGenerateCollision(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bComplex = false);
bool HandleMirror(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleArrayLinear(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleArrayRadial(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCreatePipe(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCreateRamp(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCreateSdf(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleRelax(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleProjectUV(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleRecomputeTangents(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleRevolve(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleStretch(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSpherify(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCylindrify(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleLatticeDeform(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleDisplaceByTexture(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleTransformUVs(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleBooleanTrim(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSelfUnion(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCheckManifold(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleRepairManifold(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleMeshBoolean(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleWindingNumber(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleBridge(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
// HandleBridge's edit: the strip between a mesh's two open loops. False with why, and the mesh as it was, unless that closes it.
bool BridgeLoops(UDynamicMesh& Mesh, int32& TrianglesCreated, FString& BridgeStatus);
bool HandleSegmentedSweep(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSweep(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleDuplicateAlongSpline(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandlePoke(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleQuadrangulate(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleLoopCut(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSplitNormals(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCreateProceduralMesh(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAppendTriangle(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSetVertexColor(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleBakeVertexColors(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
// append_polygons, append_cuboids, append_loft or append_tubes (Edit), all appended as one validated cage.
bool HandleAppendPolygons(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Edit);
bool HandleSetMaterialId(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleDeleteTriangles(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAppendMesh(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSetUVs(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAppendVertex(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleGetVertexPosition(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSetVertexPosition(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleTranslateMesh(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandlePackUVIslands(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleEdgeSplit(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSimplifyCollision(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleGenerateLODsGeometry(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSetLODSettings(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSetLODScreenSizes(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpGeometryHandlers
#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT

