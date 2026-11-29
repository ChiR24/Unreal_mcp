// Copyright (c) 2025 EngineWire Contributors
// Whether a person stands at a face of a footprint on the probe's nav mesh (McpNavProbe.h). One test for every reach a
// tool judges, so a layout compile_interior proves walked to is never cut off by the walk check of a move.
#include "Domains/Navigation/McpNavProbe.h"

#include "Foundation/Solvers/McpBoxSat.h"
#include "NavMesh/RecastNavMesh.h"

namespace McpNavProbe {
namespace {
// The part of a polygon inside Clip (Sutherland-Hodgman, one edge of the box at a time).
TArray<FVector2D> ClipTo(TArray<FVector2D> Corners, const FBox2D &Clip) {
  for (int32 Edge = 0; Edge < 4 && Corners.Num() > 0; ++Edge) {
    const auto Inside = [&](const FVector2D &P) { return Edge == 0 ? P.X >= Clip.Min.X : Edge == 1 ? P.X <= Clip.Max.X : Edge == 2 ? P.Y >= Clip.Min.Y : P.Y <= Clip.Max.Y; };
    const auto Cross = [&](const FVector2D &A, const FVector2D &B) {
      const double T = Edge < 2 ? ((Edge == 0 ? Clip.Min.X : Clip.Max.X) - A.X) / (B.X - A.X) : ((Edge == 2 ? Clip.Min.Y : Clip.Max.Y) - A.Y) / (B.Y - A.Y);
      return A + (B - A) * T;
    };
    TArray<FVector2D> Kept;
    for (int32 V = 0; V < Corners.Num(); ++V) {
      const FVector2D &A = Corners[V];
      const FVector2D &B = Corners[(V + 1) % Corners.Num()];
      if (Inside(A)) Kept.Add(A);
      if (Inside(A) != Inside(B)) Kept.Add(Cross(A, B));
    }
    Corners = MoveTemp(Kept);
  }
  return Corners;
}
} // namespace

bool FProbe::AtFace(const FVector2D &Center, const FVector2D &Half, double Yaw, int32 Face, double FloorZ, const TSet<uint64> *Polys, const FBox2D &Clip) const {
  if (!NavMesh) return false;
  const double R = 0.5 * PassableGap(Agent), Depth = R + Agent.CellSize;
  const FVector2D Front(FMath::Cos(Yaw), FMath::Sin(Yaw)), Side(-Front.Y, Front.X);
  const FVector2D Out = Face == 0 ? Front : Face == 1 ? -Front : Face == 2 ? Side : -Side;
  McpBoxSat::FFootprint Band;
  Band.Center = Center + Out * ((Face < 2 ? Half.X : Half.Y) + 0.5 * Depth);
  // A person's centre (the nav mesh is where centres stand) before the face: along its length, or within a standoff of
  // its middle when it is narrower than a walkway; not off past a corner of it.
  Band.Half = FVector2D(0.5 * Depth, FMath::Max(Face < 2 ? Half.Y : Half.X, R));
  Band.Yaw = FMath::Atan2(Out.Y, Out.X);
  const FVector2D Ext(Band.Half.X * FMath::Abs(Out.X) + Band.Half.Y * FMath::Abs(Out.Y), Band.Half.X * FMath::Abs(Out.Y) + Band.Half.Y * FMath::Abs(Out.X));
  TArray<FNavPoly> Found;
  if (!NavMesh->GetPolysInBox(FBox(FVector(Band.Center - Ext, FloorZ - 50.0), FVector(Band.Center + Ext, FloorZ + Agent.StepHeight + 50.0)), Found)) return false;
  for (const FNavPoly &Poly : Found) {
    TArray<FVector> Verts;
    if ((Polys && !Polys->Contains(Poly.Ref)) || !NavMesh->GetPolyVerts(Poly.Ref, Verts)) continue;
    // On the floor, not up on a low piece.
    TArray<FVector2D> Corners;
    bool bFloor = true;
    for (const FVector &Vert : Verts) {
      bFloor &= Vert.Z <= FloorZ + Agent.StepHeight;
      Corners.Add(FVector2D(Vert));
    }
    if (bFloor && Clip.bIsValid) Corners = ClipTo(MoveTemp(Corners), Clip);
    if (bFloor && Corners.Num() > 0 && McpBoxSat::Overlaps(Band, Corners)) return true;
  }
  return false;
}
} // namespace McpNavProbe
