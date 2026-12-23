// Copyright (c) 2025 EngineWire Contributors
#pragma once

// audit_hard_surface's checks of the mesh alone: hard edges and outward normals, slivers, wall thickness
// (McpHardSurfaceAuditMesh); the topology and program checks are in McpHardSurfaceAudit.

#include "HardSurface/McpHardSurface.h"

class FJsonObject;
class FJsonValue;
struct FMcpRuleJudge;

namespace McpHardSurface
{
/** A point as text, and as a JSON array to the micron. */
FString AuditAt(const FVector3d& P);
TArray<TSharedPtr<FJsonValue>> AuditVec(const FVector3d& P);
/** A triangle corner's normal. */
FVector3d HsCornerNormal(const McpSpatial::FMesh& Mesh, int32 Corner);

/** hard_edges and normals_outward: each wedge of faces between hard edges shares one normal, adjacent wedges differ,
 *  and every corner normal points out of the solid. OutFaces joins the triangles that shade as one face (McpUnionFindRoot). */
void AuditHardEdges(const McpSpatial::FMesh& Mesh, const FAuditOptions& Options, FMcpRuleJudge& Judge, const TSharedPtr<FJsonObject>& Out, TArray<int32>& OutFaces);
/** slivers: needles narrower than Thin (SliverWidthOf), in a face (Faces, from AuditHardEdges) that is itself no wider. */
void AuditSlivers(const McpSpatial::FMesh& Mesh, double Thin, TArray<int32>& Faces, const FAuditOptions& Options, FMcpRuleJudge& Judge, const TSharedPtr<FJsonObject>& Out);
/** thickness: from each sample straight into the solid, the far side at least MinThickness away. False, judging
 *  nothing, once Stop is set (read between the samples' rays). */
bool AuditThickness(const McpSpatial::FMesh& Mesh, const TArray<FVector3d>& Points, const TArray<FVector3d>& Normals, double Diagonal, const FAuditOptions& Options,
	FMcpRuleJudge& Judge, const TSharedPtr<FJsonObject>& Out, const std::atomic<bool>* Stop = nullptr);
} // namespace McpHardSurface
