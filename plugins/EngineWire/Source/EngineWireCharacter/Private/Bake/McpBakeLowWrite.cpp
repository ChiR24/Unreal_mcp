// Copyright (c) 2025 EngineWire Contributors

#include "Bake/McpBakeProof.h"

#include "Dom/JsonObject.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "McpCharJson.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

namespace McpBake
{
UStaticMesh* Repack(UStaticMesh* Low, int32 Tiles, int32 Resolution, int32 Padding, const FString& AssetPath, TFunctionRef<FString(int32 TilesUsed)> OverBudget,
	const TSharedPtr<FJsonObject>& Report, FString& Code, FString& Why)
{
	McpSpatial::FMesh Mesh;
	if (!McpSpatialMeshes::ReadStaticMesh(Low, FTransform::Identity, Mesh, Why))
	{
		Code = TEXT("READ_FAILED");
		return nullptr;
	}
	if (McpSpatialMeshes::UvLayersOf(Mesh) == 0)
	{
		Code = TEXT("LOW_NEEDS_UVS");
		Why = TEXT("The low mesh has no UV channel: unwrap it first (manage_geometry unwrap_uv or auto_uv), then bake.");
		return nullptr;
	}
	const int32 U = McpSpatialMeshes::UvProp;
	TArray<FVector3d> Pos;
	TArray<FVector2d> Uv;
	for (int32 C = 0; C < Mesh.Indices.Num(); ++C)
	{
		Pos.Add(Mesh.Positions[Mesh.Indices[C]]);
		Uv.Add(FVector2d(Mesh.CornerProps[C * Mesh.NumCornerProps + U], Mesh.CornerProps[C * Mesh.NumCornerProps + U + 1]));
	}
	TArray<FChart> Charts = FindCharts(Pos, Uv);
	for (const FChart& Chart : Charts)
		if (Chart.UvArea <= 1e-12 * FMath::Max(1.0, Chart.SurfaceArea))
		{
			Code = TEXT("LOW_NEEDS_UVS");
			Why = FString::Printf(TEXT("A UV chart of %d triangles has no UV area: unwrap the low mesh first (manage_geometry unwrap_uv or auto_uv), then bake."), Chart.Triangles.Num());
			return nullptr;
		}
	// Charts keep Padding texels clear on every side, so two charts are 2 Padding apart and dilation never crosses.
	const double Scale = FitScale(Charts, Tiles, double(Padding) / Resolution, FMath::Min(Resolution, 512));
	if (Scale <= 0.0)
	{
		Code = TEXT("ATLAS_FULL");
		Why = FString::Printf(TEXT("%d charts do not fit on %d tiles with %d texels of padding: add tiles or lower padding."), Charts.Num(), Tiles, Padding);
		return nullptr;
	}
	double Before = 0.0, After = 0.0;
	const double CvBefore = DensityCv(Pos, Uv, Resolution, &Before);
	int32 Used = 0;
	for (const FChart& Chart : Charts)
	{
		Used = FMath::Max(Used, Chart.Tile + 1);
		for (const int32 T : Chart.Triangles)
			for (int32 K = 0; K < 3; ++K)
			{
				const FVector2d P = PackedUv(Chart, Scale, Uv[T * 3 + K]);
				Uv[T * 3 + K] = P;
				Mesh.CornerProps[(T * 3 + K) * Mesh.NumCornerProps + U] = P.X;
				Mesh.CornerProps[(T * 3 + K) * Mesh.NumCornerProps + U + 1] = P.Y;
			}
	}
	const double CvAfter = DensityCv(Pos, Uv, Resolution, &After);
	// The bake's memory for the tiles the plan uses, refused before the repacked mesh is written.
	Why = OverBudget(Used);
	if (!Why.IsEmpty())
	{
		Code = TEXT("BUDGET_EXCEEDED");
		return nullptr;
	}
	TArray<UMaterialInterface*> Materials;
	for (const FStaticMaterial& M : Low->GetStaticMaterials()) Materials.Add(M.MaterialInterface);
	int32 Slots = 1;
	for (const int32 G : Mesh.TriGroups) Slots = FMath::Max(Slots, G + 1);
	Materials.SetNum(FMath::Max(Slots, Materials.Num()));
	UStaticMesh* Written = McpWriteStaticMesh(Mesh, Materials, AssetPath, FVector::ZeroVector, TEXT("box"), Code, Why);
	if (!Written) return nullptr;
	Report->SetNumberField(TEXT("charts"), Charts.Num());
	Report->SetNumberField(TEXT("tilesUsed"), Used);
	Report->SetNumberField(TEXT("texelsPerCm"), Scale * Resolution);
	Report->SetNumberField(TEXT("densityCvBefore"), CvBefore);
	Report->SetNumberField(TEXT("densityCvAfter"), CvAfter);
	Report->SetNumberField(TEXT("texelsPerCmBefore"), Before);
	Report->SetStringField(TEXT("lowMeshPath"), Written->GetPathName());
	return Written;
}
} // namespace McpBake
#endif
