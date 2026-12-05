// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/Performance/Allocate/McpBudgetAllocateSight.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UStaticMesh;
class UMaterialInterface;
class UStaticMeshComponent;
class UTexture2D;
class UWorld;

// system_control allocate_budgets: the loaded level's textures and static meshes brought within the budget manifest's
// memory budgets at once (textureMemoryMB, meshMemoryMB, and assetMemoryMB over both) by choosing how many mips each
// texture drops (its LODBias) and how many LODs each mesh drops (its MinLOD), where the picture loses least. Each asset
// is one class however many components share it (one choice serves every use). A use wants a density on the surface it
// covers: the manifest's texels a metre for a texture, for a mesh the triangles across a metre its first LOD gives the
// level's surfaces (the median, or the request's); a drop costs that surface's area for each halving of linear detail
// its density falls short of that (a mip halves texels across a metre, a LOD halves them by the square root of its
// triangle ratio), so both kinds of loss are square metres of surface an octave short. A Lagrangian dual decomposition
// over the three budgets (Foundation/Optimize/McpLagrangeChoice) prices each and picks the drops, with a lower bound on
// what any pick could cost. The per-asset caps (maxTextureSize and maxTrianglesPerMesh, the pair that fits with least
// loss) are priced the same way beside it, so the reply says what the allocation saves over the caps.
// With measured losses, each slot may also draw a variant material the level already draws (McpBudgetAllocateGroups):
// the choice is then an e-graph extraction (McpBudgetAllocateVariants), a texture paid once however many chosen
// materials sample it and not at all when none does.
namespace McpBudgetAllocate
{
constexpr double BytesPerMB = 1024.0 * 1024.0;

/** One surface that draws a texture or mesh: its area and the density the asset gives it at full size. */
struct FUse
{
	double AreaM2 = 0.0;
	double PerMetre = 0.0;
	/** With views, a texture use's wants: per quarter-octave bin, X the log2 of the texels a metre wanted, Y the screen
	 *  pixels wanting it (its square metres times the square of that density; the area no view sees wants nothing). */
	TArray<FVector2f> Needs;
	/** With views, a mesh use's LOD in each view with nothing dropped (INDEX_NONE: outside it), the screen pixels it
	 *  covers there and the pixels a centimetre of the mesh spans there; Pixels, the most it covers in any view. */
	TArray<int8> ViewLods;
	TArray<float> ViewPixels;
	TArray<float> ViewPixelsPerCm;
	double Pixels = 0.0;
	/** A texture use: the slot group (FProblem::Groups) it is drawn on, and the candidate material of that group drawing
	 *  it (0, the material drawn now); it counts only while the group picks that candidate. INDEX_NONE: always. */
	int32 Group = INDEX_NONE;
	int32 Candidate = 0;
	/** A mesh use whose component overrides the mesh's MinLOD: the LOD it never draws finer than, whatever MinLOD the
	 *  mesh is given, so no drop of the mesh changes it. INDEX_NONE: it follows the mesh's. */
	int32 OwnMinLOD = INDEX_NONE;
};

/** One texture and every surface drawing it. */
struct FTexture
{
	TWeakObjectPtr<UTexture2D> Texture;
	FString Path;
	int32 Side = 0;
	int32 LODBias = 0;
	/** Bytes of each mip as built for the running platform, largest first. */
	TArray<double> MipBytes;
	TArray<FUse> Uses;
	/** Per drop, the loss rendered on the views (squared error over their pixels), when measured: replaces the model. */
	TArray<double> Measured;
	/** Something no material pick changes samples it too (another kind of component, a slot not judged): always held. */
	bool bPinned = false;
	/** Its source pixels' identity (a hash of them, as the editor keeps it): equal for copies of the same image. */
	FGuid Content;
	/** With measure: the level's rendered loss per modelled loss, for uses only a pick would draw. */
	double RenderedPerModeled = 0.0;
};

/** How far a LOD strays from the first: root mean square distance (cm, unscaled; -1 unmeasured), normal angle
 *  (radians) and texture coordinate (UV units) at the nearest point of the same material. */
struct FLodDeviation
{
	double Cm = 0.0;
	double NormalRadians = 0.0;
	double Uv = 0.0;
};

/** One static mesh, every component drawing it, and each LOD's triangles and bytes as built. */
struct FMesh
{
	TWeakObjectPtr<UStaticMesh> Mesh;
	FString Path;
	int32 MinLOD = 0;
	TArray<double> LodTriangles;
	TArray<double> LodBytes;
	/** Per LOD, how far it strays from the first (LodDeviationsOf). */
	TArray<FLodDeviation> LodDeviation;
	/** Sections each LOD draws (a draw call each per pass). */
	TArray<double> LodSections;
	/** Per use: the component's surface (square metres); PerMetre is its first LOD's triangles across a metre. */
	TArray<FUse> Uses;
	/** Per drop, the loss rendered on the views, when measured (FTexture::Measured). */
	TArray<double> Measured;
};

/** The wants of one slot of a component as the views see it (FUse::Needs); its seen area in OutSeenM2. */
TArray<FVector2f> NeedsOf(FSight& Sight, const UStaticMeshComponent& Component, const FSurface& Surface, int32 Slot, double SlotAreaM2, double& OutSeenM2);
/** A mesh use as the views see it (FUse::ViewLods, ViewPixels, ViewPixelsPerCm, Pixels): the LOD the engine draws the
 *  component at in each with nothing dropped, and the pixels of its surface (AreaM2) each view sees. */
void ViewLodsOf(FSight& Sight, const UStaticMeshComponent& Component, const FSurface& Surface, double AreaM2, FUse& Use);
TArray<FLodDeviation> LodDeviationsOf(const UStaticMesh& Mesh);

/** A material the level's static meshes draw: the textures (FProblem::Textures) it samples, and how it renders. */
struct FMaterial
{
	TWeakObjectPtr<UMaterialInterface> Material;
	FString Path;
	TArray<int32> Textures;
	int32 Blend = 0;
	int32 Shading = 0;
	bool bTwoSided = false;
	/** The surface the views see drawing it now (square metres; all of it without views). */
	double SeenM2 = 0.0;
};

/** Every component slot drawing one material on one mesh: one choice of material serves them all. Candidates hold
 *  material indices (FProblem::Materials), the first the one drawn now, the rest variants that may replace it; SwapLoss
 *  is each one's loss rendered on the views (0 for the first). */
struct FSlotGroup
{
	TArray<TWeakObjectPtr<UStaticMeshComponent>> Components;
	TWeakObjectPtr<UStaticMesh> Mesh;
	int32 Slot = 0;
	double SeenM2 = 0.0;
	TArray<int32> Candidates;
	TArray<double> SwapLoss;
	/** Per component, its override materials as found, to put back after a measure. */
	TArray<TArray<TWeakObjectPtr<UMaterialInterface>>> Overrides;
};

struct FProblem;
/** The textures the loaded level's static meshes draw, with built data (NotBuilt counts those without), the materials
 *  sampling them and the slot groups drawing those. */
void Gather(UWorld* World, FSight& Sight, FProblem& Problem, int32& OutNotBuilt);
/** Up to MaxVariants variants for each slot group: materials the level already draws that the views see, rendering the
 *  same way (blend mode, shading model, sidedness), those sampling the most of the same images first (textures whose
 *  source pixels are identical), then those sharing its base material, then the most seen; with the
 *  uses each variant's textures would have on the group's surface. */
void AddVariants(FSight& Sight, FProblem& Problem, int32 MaxVariants);
/** Sets a group's slot to its candidate (INDEX_NONE: back to the overrides found), render state only. */
void SetCandidate(FProblem& Problem, int32 Group, int32 Candidate);
int32 CountVariants(const FProblem& Problem);
/** The static meshes the level's visible components draw (not Nanite: its own streaming ignores MinLOD). */
void GatherMeshes(UWorld* World, FSight& Sight, TArray<FMesh>& Out);
/** The detail every mesh use wants: Requested, else the median of the uses at their first LOD. */
double MeshTargetOf(const TArray<FMesh>& Meshes, double Requested);
double MeshBytesAt(const FMesh& Mesh, int32 Drop);
/** What a mesh's uses lose with its first Drop LODs dropped, in square metres an octave short of Target (Target 0: of
 *  the LOD the nearest view seeing each would draw). */
double MeshLossAt(const FMesh& Mesh, int32 Drop, double Target);
int32 MeshMaxDrop(const FMesh& Mesh);
/** The LODs a cap on triangles drops: to the first LOD within it, or the last. */
int32 MeshDropForCap(const FMesh& Mesh, double MaxTriangles);

/** The texel density every use wants: the manifest's, else the median of the uses at full size. */
double TargetOf(const TArray<FTexture>& Textures, double ManifestTarget);

/** The bytes a texture keeps when it drops Drop mips. */
double BytesAt(const FTexture& Texture, int32 Drop);
/** What a texture's uses lose when it drops Drop mips: each use's area times the mips its density falls further short
 *  of the target by (density past the target is worth nothing), in square metre mips; Target 0: of each use's own
 *  wants from the views. Picks (per slot group, its candidate; null: each draws its own) says which uses count; a
 *  measured loss is shared by the views' pixels drawing it (the area without views), so a use the picks add loses its
 *  share too. The sum of UseLossAt over the uses that count. */
double LossAt(const FTexture& Texture, int32 Drop, double Target, const TArray<int32>* Picks = nullptr);
double UseLossAt(const FTexture& Texture, int32 Use, int32 Drop, double Target);
/** The model's loss of the uses drawn now, rendered or not. */
double ModeledNow(const FTexture& Texture, int32 Drop, double Target);
/** The most mips a texture may drop: down to 32 texels a side, or its last mip. */
int32 MaxDrop(const FTexture& Texture);

/** A view's frame time as BaseMs plus MsPerTriangle per triangle it draws and MsPerDraw per draw call (fitted to
 *  traces of the level at different detail). */
struct FFrameModel
{
	double BaseMs = 0.0;
	double MsPerTriangle = 0.0;
	double MsPerDraw = 0.0;
};

/** What is allocated and within what: budgets of texture, mesh and all asset bytes, and per view of triangles drawn,
 *  draw calls and frame time (0: none), and the two targets (0: the views' wants). */
struct FProblem
{
	TArray<FTexture> Textures;
	TArray<FMesh> Meshes;
	TArray<FMaterial> Materials;
	TArray<FSlotGroup> Groups;
	double TextureBudget = 0.0;
	double MeshBudget = 0.0;
	double AssetBudget = 0.0;
	double TexelTarget = 1.0;
	double MeshTarget = 1.0;
	/** The views' names; a mesh use's ViewLods are in this order. */
	TArray<FString> Views;
	double TrianglesPerView = 0.0;
	double DrawCallsPerView = 0.0;
	double FrameMs = 0.0;
	FFrameModel Frame;
};

/** One budget a plan keeps within: what it counts, for which view, and its limit. */
enum class ERow : uint8
{
	TextureMemory,
	MeshMemory,
	AssetMemory,
	Triangles,
	DrawCalls,
	FrameMs
};
struct FRow
{
	ERow Kind = ERow::TextureMemory;
	int32 View = INDEX_NONE;
	double Limit = 0.0;
};
/** Every budget the problem sets, memory first, then each view's. */
TArray<FRow> RowsOf(const FProblem& Problem);
/** What a texture at a drop, or a mesh at a drop, takes of a row. */
double TextureUse(const FProblem& Problem, const FRow& Row, int32 At, int32 Drop);
double MeshUse(const FProblem& Problem, const FRow& Row, int32 At, int32 Drop);
const TCHAR* RowName(ERow Kind);

struct FPlan
{
	TArray<int32> Drops;
	TArray<int32> MeshDrops;
	double Bytes = 0.0;
	double MeshBytes = 0.0;
	double Loss = 0.0;
	double TextureLoss = 0.0;
	double MeshLoss = 0.0;
	/** Rendered loss of the variant materials picked. */
	double SwapLoss = 0.0;
	/** Per slot group, its candidate (empty: each draws its own); per texture, whether any picked material samples it
	 *  (an unsampled texture costs nothing: the level no longer references it). */
	TArray<int32> Picks;
	TArray<bool> Used;
	int32 Swaps = 0;
	/** The Lagrangian rounds of e-graph extraction (0: no variants, the multiple-choice solver alone). */
	int32 ExtractRounds = 0;
	double LowerBound = 0.0;
	/** Why there is no lower bound (empty when there is one). */
	FString BoundNote;
	int32 Rounds = 0;
	int32 Cap = 0;
	double TriangleCap = 0.0;
	bool bFits = false;
	/** The allocation is proven the least loss within the budgets. */
	bool bOptimal = false;
	/** Per row of RowsOf: its use, and its final price (loss per unit; per MB for memory). */
	TArray<double> RowUse;
	TArray<double> Prices;
};

/** Sets Plan's bytes, losses and whether it fits from its drops. */
void Price(const FProblem& Problem, FPlan& Plan);
/** The least-loss drops within every budget (McpLagrangeChoice). */
FPlan Allocate(const FProblem& Problem);
/** From Start (Allocate's pick, every group on its own material), the Lagrangian decomposition again with each price
 *  round's choice an e-graph extraction: each slot group a class of its candidates, each candidate pointing at its
 *  material's class, each material at the texture classes it samples, each texture class a leaf per drop, each mesh a
 *  class of its LOD drops. DAG cost pays a shared texture once and an unsampled one not at all. The least-loss pick
 *  found within every budget, and a lower bound from the exact extraction at the best prices. */
FPlan AllocateVariants(const FProblem& Problem, const FPlan& Start);
/** The variant problem solved exactly as an answer-set program (McpBudgetAllocateExact): the e-graph's extraction with
 *  one drop per texture whichever materials sample it, each use's loss counted while its group picks its candidate,
 *  the budgets as hard sums. Started from Hint. OutBound: what no pick within the budgets can lose less than, when the
 *  solver proved its optimum (else 0, OutNote says why); OutPlan the optimum (or best found), priced. */
bool ExactVariants(const FProblem& Problem, const FPlan& Hint, double BudgetSeconds, FPlan& OutPlan, double& OutBound, FString& OutNote);
/** The per-asset caps: the power-of-two texture side and mesh triangle cap pair that fits every budget with least loss. */
FPlan CapAt(const FProblem& Problem);

bool Handle(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpBudgetAllocate
