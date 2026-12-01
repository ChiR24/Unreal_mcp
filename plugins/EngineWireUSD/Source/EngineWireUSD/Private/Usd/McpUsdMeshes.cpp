// Copyright (c) 2025 EngineWire Contributors
//
// verify_usd's mesh checks (McpUsdPxr.h): each mesh's topology as authored, then its geometry as the engine imports it
// (UsdToUnreal::ConvertGeomMesh, the conversion the USD importer and the USD Stage actor use, in centimetres and Z up),
// read by check_mesh's analysis; then UVs, a bound material and the extent other tools cull it by.

#include "Usd/McpUsdPxr.h"

#if MCP_HAS_USD // OpenUSD is linked (EngineWireUSD.Build.cs)

#include "Domains/Inspect/MeshCheck/McpMeshCheck.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "USDGeomMeshConversion.h"

#include "USDIncludesStart.h"
#include "pxr/usd/sdf/types.h"
#include "pxr/usd/usd/primRange.h"
#include "pxr/usd/usdGeom/mesh.h"
#include "pxr/usd/usdGeom/primvarsAPI.h"
#include "pxr/usd/usdGeom/subset.h"
#include "pxr/usd/usdGeom/tokens.h"
#include "pxr/usd/usdShade/materialBindingAPI.h"
#include "USDIncludesEnd.h"

namespace McpUsd
{
namespace
{
struct FTally
{
	TArray<FString> Topology, InsideOut, Flipped, NonManifold, Degenerate, Open, NoUvs, Unbound, NoExtent, StaleExtent;
	int32 Meshes = 0;
	int64 Triangles = 0;
};

FString Path(const pxr::UsdPrim& Prim) { return ToFString(Prim.GetPath().GetString()); }

// Why the authored topology cannot be a mesh, or empty when it can.
FString TopologyFault(const pxr::VtVec3fArray& Points, const pxr::VtIntArray& Counts, const pxr::VtIntArray& Indices)
{
	if (Points.empty() || Counts.empty())
	{
		return TEXT("no points or no faces");
	}
	int64 Sum = 0;
	for (const int32 Count : Counts)
	{
		if (Count < 3)
		{
			return FString::Printf(TEXT("a face of %d corners"), Count);
		}
		Sum += Count;
	}
	if (Sum != static_cast<int64>(Indices.size()))
	{
		return FString::Printf(TEXT("faceVertexCounts add up to %lld corners but faceVertexIndices has %d"), Sum, static_cast<int32>(Indices.size()));
	}
	for (const int32 Index : Indices)
	{
		if (Index < 0 || Index >= static_cast<int32>(Points.size()))
		{
			return FString::Printf(TEXT("index %d outside its %d points"), Index, static_cast<int32>(Points.size()));
		}
	}
	return FString();
}

bool HasUvs(const pxr::UsdPrim& Prim)
{
	for (const pxr::UsdGeomPrimvar& Each : pxr::UsdGeomPrimvarsAPI(Prim).GetPrimvarsWithValues())
	{
		const pxr::SdfValueTypeName Type = Each.GetTypeName();
		if (Type.GetRole() == pxr::SdfValueRoleNames->TextureCoordinate || Each.GetPrimvarName() == pxr::TfToken("st") || Each.GetPrimvarName() == pxr::TfToken("uv"))
		{
			return true;
		}
	}
	return false;
}

bool HasMaterial(const pxr::UsdGeomMesh& Mesh)
{
	if (pxr::UsdShadeMaterialBindingAPI(Mesh.GetPrim()).ComputeBoundMaterial())
	{
		return true;
	}
	for (const pxr::UsdGeomSubset& Subset : pxr::UsdShadeMaterialBindingAPI(Mesh.GetPrim()).GetMaterialBindSubsets())
	{
		if (pxr::UsdShadeMaterialBindingAPI(Subset.GetPrim()).ComputeBoundMaterial())
		{
			return true;
		}
	}
	return Mesh.GetDisplayColorPrimvar().HasAuthoredValue();  // drawn in its display colour
}

void CheckExtent(const pxr::UsdGeomMesh& Mesh, const pxr::VtVec3fArray& Points, FTally& Tally)
{
	pxr::VtVec3fArray Authored, Computed;
	if (!Mesh.GetExtentAttr().Get(&Authored, pxr::UsdTimeCode::EarliestTime()) || Authored.size() != 2)
	{
		Tally.NoExtent.Add(Path(Mesh.GetPrim()));
		return;
	}
	if (!pxr::UsdGeomPointBased::ComputeExtent(Points, &Computed) || Computed.size() != 2)
	{
		return;
	}
	const double Slack = 1e-4 * (Computed[1] - Computed[0]).GetLength() + 1e-6;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		if (Computed[0][Axis] < Authored[0][Axis] - Slack || Computed[1][Axis] > Authored[1][Axis] + Slack)
		{
			Tally.StaleExtent.Add(Path(Mesh.GetPrim()));
			return;
		}
	}
}

void CheckMesh(const pxr::UsdGeomMesh& Mesh, FTally& Tally)
{
	const pxr::UsdPrim Prim = Mesh.GetPrim();
	if (pxr::UsdGeomImageable(Prim).ComputePurpose() == pxr::UsdGeomTokens->guide)
	{
		return;  // drawn only as a guide in tools, never imported
	}
	++Tally.Meshes;
	pxr::VtVec3fArray Points;
	pxr::VtIntArray Counts, Indices;
	Mesh.GetPointsAttr().Get(&Points, pxr::UsdTimeCode::EarliestTime());
	Mesh.GetFaceVertexCountsAttr().Get(&Counts, pxr::UsdTimeCode::EarliestTime());
	Mesh.GetFaceVertexIndicesAttr().Get(&Indices, pxr::UsdTimeCode::EarliestTime());
	const FString Fault = TopologyFault(Points, Counts, Indices);
	if (!Fault.IsEmpty())
	{
		Tally.Topology.Add(FString::Printf(TEXT("%s: %s"), *Path(Prim), *Fault));
		return;
	}
	FMeshDescription Description;
	FStaticMeshAttributes(Description).Register();
	UsdUtils::FUsdPrimMaterialAssignmentInfo Materials;
	UsdToUnreal::FUsdMeshConversionOptions Options;
	Options.TimeCode = pxr::UsdTimeCode::EarliestTime();
	if (!UsdToUnreal::ConvertGeomMesh(Prim, Description, Materials, Options))
	{
		Tally.Topology.Add(FString::Printf(TEXT("%s: the engine's USD mesh conversion refused it"), *Path(Prim)));
		return;
	}
	TArray<FVector3f> Positions;
	TArray<int32> Corners;
	McpMeshCheck::ReadDescriptionTriangles(Description, Positions, Corners);
	const McpMeshCheck::FReport Report = McpMeshCheck::Analyze(Positions, Corners);
	Tally.Triangles += Report.Triangles;
	const auto Note = [&Prim](TArray<FString>& List, int32 Count) { if (Count > 0) { List.Add(FString::Printf(TEXT("%s (%d)"), *Path(Prim), Count)); } };
	Note(Tally.InsideOut, Report.InsideOutParts);
	Note(Tally.Flipped, Report.FlippedEdges);
	Note(Tally.NonManifold, Report.NonManifoldEdges);
	Note(Tally.Degenerate, Report.DegenerateTriangles);
	Note(Tally.Open, Report.Holes);
	if (!HasUvs(Prim))
	{
		Tally.NoUvs.Add(Path(Prim));
	}
	if (!HasMaterial(Mesh))
	{
		Tally.Unbound.Add(Path(Prim));
	}
	CheckExtent(Mesh, Points, Tally);
}

void Walk(const pxr::UsdPrimRange& Range, FTally& Tally)
{
	for (const pxr::UsdPrim& Prim : Range)
	{
		if (Prim.IsA<pxr::UsdGeomMesh>())
		{
			CheckMesh(pxr::UsdGeomMesh(Prim), Tally);
		}
	}
}
} // namespace

void CheckMeshes(const pxr::UsdStageRefPtr& Stage, FMcpUsdReport& Out)
{
	FTally Tally;
	Walk(Stage->Traverse(), Tally);
	for (const pxr::UsdPrim& Prototype : Stage->GetPrototypes())
	{
		Walk(pxr::UsdPrimRange(Prototype), Tally);  // an instanced mesh once, as the engine imports it once
	}
	Out.Number(TEXT("meshes"), Tally.Meshes);
	Out.Number(TEXT("triangles"), static_cast<double>(Tally.Triangles));
	Out.Add(true, TEXT("bad_topology"), TEXT("Meshes whose faces cannot be built: a face of fewer than three corners, counts that do not match the indices, an index past the points."), Tally.Topology);
	Out.Add(true, TEXT("inside_out"), TEXT("Meshes with closed pieces wound inward (count of pieces): the engine culls the side a viewer sees. manage_asset harden_mesh turns them once imported, or fix the orientation in the source."), Tally.InsideOut);
	Out.Add(true, TEXT("flipped"), TEXT("Meshes with faces wound against their neighbours (count of edges): they render dark or vanish from one side."), Tally.Flipped);
	Out.Add(true, TEXT("non_manifold"), TEXT("Meshes with edges shared by three or more faces (count of edges): collision, booleans and Nanite fallbacks break on them."), Tally.NonManifold);
	Out.Add(true, TEXT("stale_extent"), TEXT("Meshes whose authored extent does not hold their points: renderers that cull by extent drop them while they are still on screen."), Tally.StaleExtent);
	Out.Add(false, TEXT("degenerate"), TEXT("Meshes with faces of no area (count of faces): dropped when built."), Tally.Degenerate);
	Out.Add(false, TEXT("open"), TEXT("Meshes with holes (count of holes): right for a plane or a shell, wrong for a solid."), Tally.Open);
	Out.Add(false, TEXT("no_uvs"), TEXT("Meshes with no texture coordinates: textures cannot map on them and no lightmap UVs can be packed from them."), Tally.NoUvs);
	Out.Add(false, TEXT("unbound_material"), TEXT("Meshes with no material bound and no display colour: they come in with the engine's default material."), Tally.Unbound);
	Out.Add(false, TEXT("no_extent"), TEXT("Meshes with no authored extent: tools that read it compute it on every load."), Tally.NoExtent);
}
} // namespace McpUsd

#endif // MCP_HAS_USD
