// Copyright (c) 2025 EngineWire Contributors
// A nav mesh built away from the level: a world of its own (an editor world, never shown or saved) holding a floor, the
// solids a layout would place (static meshes as they are, or boxes) and a bounds volume, its Recast nav mesh built for
// an agent of the radius and height asked, and paths read on it. A layout solver asks it whether a person can walk
// where the layout says (the engine in the loop), each round moving the solids and building again, without touching
// the level the user has open.
#pragma once

#include "CoreMinimal.h"

class AActor;
class ARecastNavMesh;
class UStaticMesh;
class UWorld;

namespace McpNavProbe {
struct FReach {
  bool bReached = false;
  FString Reason;          // ok, start_off_navmesh, goal_off_navmesh, no_path, partial, or why it could not ask
  FVector End = FVector::ZeroVector; // where the goal met the nav mesh
  double Length = 0;
};

// The agent a nav mesh is built for and the voxels it is built on (cm).
struct FAgent {
  double Radius = 34.0, Height = 144.0, StepHeight = 35.0, CellSize = 19.0, CellHeight = 10.0;
  double TileSize = 1000.0; // the nav mesh tile side, which sets how many layers a tile stacks
  double MaxSlopeDeg = 44.0; // the steepest ground it walks
};

// The agent and cells the level's own navigation builds for: its Recast nav mesh when it has one, else the project's
// default agent on the Recast nav mesh's configured cells.
ENGINEWIRE_API FAgent LevelAgent(UWorld *World);

// The narrowest gap between two solids that this agent's nav mesh walks through wherever the gap falls on its cells:
// Recast marks solid each cell a solid touches, then pulls the walkable floor in by the radius rounded up to cells.
ENGINEWIRE_API double PassableGap(const FAgent &Agent);

// The level's default Recast nav mesh set to CellCm cells and rebuilt, as configure_nav_mesh_settings cellSize sets it
// (Modify first, so the caller's open transaction takes it back); false with the reason when the level has none, or
// when it lies in a level outside the active caller's paths.
ENGINEWIRE_API bool SetLevelCells(UWorld *World, double CellCm, FString &OutWhy);

class ENGINEWIRE_API FProbe {
public:
  // A world over Bounds (its floor at Bounds.Min.Z, the bounds volume to Bounds.Max.Z) whose nav mesh is built for
  // Agent; false with the reason.
  bool Begin(const FBox &Bounds, const FAgent &Agent, FString &OutWhy);
  ~FProbe();
  // A solid box, Half about Center, turned Yaw degrees about Z; its index.
  int32 AddBox(const FVector &Center, const FVector &Half, double Yaw);
  // A static mesh as it stands (its own collision); its index.
  int32 AddMesh(UStaticMesh &Mesh, const FTransform &Transform);
  // Ground or any walkable surface given as triangles (world cm, counter-clockwise seen from above), its triangles its
  // collision (McpNavProbeSurface.cpp); its index, INDEX_NONE when it cannot be made.
  int32 AddSurface(const TArray<FVector> &Vertices, const TArray<int32> &Triangles);
  // An actor of the level as it draws: each static mesh it holds, else a box of its drawn bounds; its first index.
  int32 AddActor(const AActor &Actor);
  // Stands a solid where Transform puts what it stands for (a mesh's pivot; a box's centre).
  void Move(int32 Solid, const FTransform &Transform);
  // Builds the nav mesh, waiting for it; false with the reason.
  bool Build(FString &OutWhy);
  // A path from From to To, each end found within Extent of the nav mesh.
  FReach Path(const FVector &From, const FVector &To, const FVector &Extent) const;
  // The nav mesh's polygons a person reaches from any of Starts (each found within Extent of the mesh).
  TSet<uint64> Reachable(const TArray<FVector> &Starts, const FVector &Extent) const;
  // The outlines of those of Polys that cover at least a cell of Box's plan, within its height.
  TArray<TArray<FVector>> PolysIn(const FBox &Box, const TSet<uint64> &Polys) const;
  // The layers the built nav mesh stacks (a storey, a roof, a landing over another): the most in any one tile and the
  // tile layers in all. A level nav mesh holds AverageLayersPerTile times the tiles its bounds span by its own count,
  // which falls a tile short on each axis when the bounds straddle tile edges; past that it drops tiles.
  void Layers(int32 &OutMost, int32 &OutTotal) const;
  // Whether the nav mesh lies within Extent of Point.
  bool OnMesh(const FVector &Point, const FVector &Extent) const;
  // Whether the nav mesh within Extent of Point is one of Polys.
  bool Over(const FVector &Point, const FVector &Extent, const TSet<uint64> &Polys) const;
  // Whether a person stands at a face of a footprint (Center, Half, Yaw in radians; Face 0 its front +X, 1 its back, 2
  // its +Y side, 3 its -Y side): mesh of Polys (any mesh when null) on the floor at FloorZ, within a standoff (half the
  // passable gap: where the mesh lies off a solid) and a cell of that face, along it (within a standoff of its middle
  // when it is narrower than a walkway), and only its part inside Clip when Clip is valid (McpNavProbeFace.cpp).
  bool AtFace(const FVector2D &Center, const FVector2D &Half, double Yaw, int32 Face, double FloorZ, const TSet<uint64> *Polys, const FBox2D &Clip) const;
  double BuildSeconds = 0;

private:
  UWorld *World = nullptr;
  ARecastNavMesh *NavMesh = nullptr;
  TArray<AActor *> Solids;
  TArray<FVector> Offsets; // per solid: its centre from what it stands for, in that frame (a mesh stood as a box)
  FAgent Agent;
  FBox Area = FBox(ForceInit);
  bool bTuned = false;
};
} // namespace McpNavProbe
