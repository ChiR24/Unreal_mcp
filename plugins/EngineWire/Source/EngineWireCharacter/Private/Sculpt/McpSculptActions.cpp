// Copyright (c) 2025 EngineWire Contributors

#include "Sculpt/McpSculptRequest.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "EngineWireSubsystem.h"
#include "McpCharJson.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "EditorAssetLibrary.h"
#include "Engine/StaticMesh.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInterface.h"
#endif

namespace McpSculpt
{
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
bool HandleCompileSculpt(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const double Start = FPlatformTime::Seconds();
	FString Why, AssetPath;
	auto Fail = [&](const FString& Message, const TCHAR* Code)
	{
		Self.SendAutomationError(Socket, RequestId, Message, Code);
		return true;
	};
	TArray<FStrokeSpec> Strokes;
	if (!ReadStrokes(Payload, Strokes, Why)) return Fail(Why, TEXT("INVALID_ARGUMENT"));
	if (!McpCharJson::OutputPath(Payload, TEXT("/Game/GeneratedMeshes/"), TEXT("SM_Sculpt"), AssetPath, Why)) return Fail(Why, TEXT("INVALID_PATH"));
	{
		// A static mesh there is replaced in place; any other asset there is refused before the sculpt runs.
		UObject* Existing = nullptr;
		FString PathCode;
		if (!McpCheckOwnOutputPath(AssetPath, UStaticMesh::StaticClass(), nullptr, Existing, Why, PathCode)) return Fail(Why, *PathCode);
	}
	McpSpatial::FMesh Source;
	UStaticMesh* SourceAsset = nullptr;
	const FString SourcePath = McpCharJson::String(Payload, TEXT("meshPath"), TEXT(""));
	if (!SourcePath.IsEmpty())
	{
		SourceAsset = Cast<UStaticMesh>(UEditorAssetLibrary::LoadAsset(SourcePath));
		if (!SourceAsset) return Fail(FString::Printf(TEXT("No static mesh at '%s'."), *SourcePath), TEXT("ASSET_NOT_FOUND"));
		if (!McpSpatialMeshes::ReadStaticMesh(SourceAsset, FTransform::Identity, Source, Why)) return Fail(Why, TEXT("READ_FAILED"));
	}
	FBox3d Box(ForceInit);
	for (const FVector3d& P : Source.Positions) Box += P;
	double MaxBlend = 0.0;
	bool bAdds = Source.NumTriangles() > 0;
	for (const FStrokeSpec& S : Strokes)
	{
		if (S.Stroke.Op != FStroke::EOp::Carve && S.Stroke.Op != FStroke::EOp::Paint) Box += S.Stroke.Bounds();
		bAdds |= S.Stroke.Op == FStroke::EOp::Add;
		MaxBlend = FMath::Max(MaxBlend, S.Stroke.Blend);
	}
	if (!bAdds) return Fail(TEXT("Nothing to sculpt: give meshPath (a static mesh to solidify) or at least one add stroke."), TEXT("INVALID_ARGUMENT"));
	const double Longest = Box.GetSize().GetMax();
	const int32 Resolution = int32(McpCharJson::Number(Payload, TEXT("resolution"), 128, 16, 384));
	const double Voxel = McpCharJson::Number(Payload, TEXT("voxelSize"), Longest / Resolution, 1e-3, 1e5);
	// The narrow band holds the distance three voxels out, or past the widest blend, so smooth unions see true values.
	const double Band = FMath::Max(3.0 * Voxel, MaxBlend + 2.0 * Voxel);
	const int32 Pad = FMath::CeilToInt32(Band / Voxel) + 1;
	const FVector3d Cells = Box.GetSize() / Voxel + FVector3d(2 * Pad + 1);
	if (Cells.GetMax() > 512 || Cells.X * Cells.Y * Cells.Z > 64e6)
		return Fail(FString::Printf(TEXT("A %.0f x %.0f x %.0f grid is too large (512 per side, 64 million nodes): raise voxelSize or lower resolution."), Cells.X, Cells.Y, Cells.Z), TEXT("GRID_TOO_LARGE"));
	FGrid Grid;
	Grid.Init(Box, Voxel, Pad, float(Band));
	const int64 Inside = Source.NumTriangles() > 0 ? Solidify(Source, Band, Grid) : 0;
	for (const FStrokeSpec& S : Strokes)
	{
		if (S.Stroke.Op != FStroke::EOp::Paint) ApplyStroke(S.Stroke, Band, Grid);
	}
	McpSpatial::FMesh Mesh = Extract(Grid);
	if (Mesh.NumTriangles() == 0) return Fail(TEXT("The sculpt leaves no solid (every stroke carves, or the source has no inside)."), TEXT("EMPTY_RESULT"));
	const double RawVolume = Volume(Mesh);
	// Taubin lambda|mu, and the same steps of plain Laplacian smoothing on a copy for comparison.
	const int32 Iterations = int32(McpCharJson::Number(Payload, TEXT("smoothIterations"), 10, 0, 500));
	const double Lambda = McpCharJson::Number(Payload, TEXT("lambda"), 0.5, 0.01, 1.0);
	const double PassBand = McpCharJson::Number(Payload, TEXT("passBand"), 0.1, 0.01, 1.0 / Lambda - 0.01);
	const double Mu = TaubinMu(Lambda, PassBand);
	const TArray<TArray<int32>> Ring = Rings(Mesh);
	TArray<FVector3d> Laplacian = Mesh.Positions;
	Smooth(Laplacian, Ring, Iterations, Lambda, 0.0);
	const TArray<FVector3d> Extracted = Mesh.Positions;
	Smooth(Mesh.Positions, Ring, Iterations, Lambda, Mu);
	const int32 Unsmoothed = Iterations > 0 ? UncrossSmoothing(Mesh, Extracted, Ring, 1e-6 * Box.GetSize().Size()) : 0;
	McpSpatial::FMesh LaplacianMesh;
	LaplacianMesh.Positions = MoveTemp(Laplacian);
	LaplacianMesh.Indices = Mesh.Indices;
	const double LaplacianVolume = Volume(LaplacianMesh);
	const double Tolerance = McpCharJson::Number(Payload, TEXT("tolerance"), Voxel, 1e-6, 1e5);
	const double MaxVolumeChange = McpCharJson::Number(Payload, TEXT("maxVolumeChange"), 0.01, 0.0, 1.0);
	int32 Failed = 0;
	const TSharedPtr<FJsonObject> Rules = Prove(Mesh, Grid, Strokes, Tolerance, RawVolume, MaxVolumeChange, Failed);
	TArray<int32> Painted, Reached;
	AssignGroups(Mesh, Source.NumTriangles() > 0 ? &Source : nullptr, Strokes, Painted, Reached);
	// paint: each paint stroke reached some of the surface (one that reaches none marks nothing, which is a mistake).
	// One that reached it but was painted over whole by later strokes shows nothing either: the text counts those.
	int32 Paints = 0, PaintMissed = 0, PaintCovered = 0;
	for (int32 S = 0; S < Strokes.Num(); ++S)
	{
		if (Strokes[S].Stroke.Op != FStroke::EOp::Paint) continue;
		++Paints;
		PaintMissed += Reached[S] == 0 ? 1 : 0;
		PaintCovered += Reached[S] > 0 && Painted[S] == 0 ? 1 : 0;
	}
	if (Paints > 0)
	{
		Failed += PaintMissed;
		Rules->SetObjectField(TEXT("paint"), McpCharJson::Rule(Paints, PaintMissed,
			FString::Printf(TEXT("%d paint strokes, %d reaching no surface, %d painted over whole by later strokes"), Paints, PaintMissed, PaintCovered)));
	}
	SetVertexNormals(Mesh);
	int32 Slots = 1;
	for (const int32 G : Mesh.TriGroups) Slots = FMath::Max(Slots, G + 1);
	TArray<UMaterialInterface*> Materials;
	Materials.Init(nullptr, Slots);
	if (SourceAsset)
	{
		const TArray<FStaticMaterial>& Static = SourceAsset->GetStaticMaterials();
		for (int32 I = 0; I < Static.Num() && I < Slots; ++I) Materials[I] = Static[I].MaterialInterface;
	}
	FString Code;
	const FString Collision = McpCharJson::String(Payload, TEXT("collision"), TEXT("none")).ToLower();
	if (Collision != TEXT("box") && Collision != TEXT("complex") && Collision != TEXT("none")) return Fail(FString::Printf(TEXT("collision '%s' is not box, complex or none"), *Collision), TEXT("INVALID_ARGUMENT"));
	UStaticMesh* Written = McpWriteStaticMesh(Mesh, Materials, AssetPath, FVector::ZeroVector, Collision, Code, Why);
	if (!Written) return Fail(Why, *Code);
	// stored: the asset as the engine built it is still the closed solid that was proved.
	McpSpatial::FMesh Stored;
	if (!McpSpatialMeshes::ReadStaticMesh(Written, FTransform::Identity, Stored, Why)) return Fail(FString::Printf(TEXT("%s was written but could not be read back: %s"), *Written->GetPathName(), *Why), TEXT("READ_BACK_FAILED"));
	const McpSpatial::FTopology StoredTop = McpSpatialMeshes::SurfaceTopology(Stored, false);
	const double FinalVolume = Volume(Mesh);
	const bool bStored = StoredTop.bManifold && FMath::Abs(StoredTop.Volume - FinalVolume) <= 1e-4 * FMath::Abs(FinalVolume) && StoredTop.Triangles == Mesh.NumTriangles();
	Failed += bStored ? 0 : 1;
	Rules->SetObjectField(TEXT("stored"), McpCharJson::Rule(1, bStored ? 0 : 1, FString::Printf(TEXT("read back: %d triangles, manifold %s, volume %.6g against %.6g"), StoredTop.Triangles, StoredTop.bManifold ? TEXT("yes") : TEXT("no"),
		StoredTop.Volume, FinalVolume)));
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("assetPath"), Written->GetPathName());
	Result->SetStringField(TEXT("verdict"), Failed == 0 ? TEXT("pass") : TEXT("fail"));
	Result->SetNumberField(TEXT("failed"), Failed);
	Result->SetObjectField(TEXT("rules"), Rules);
	Result->SetNumberField(TEXT("voxelSize"), Voxel);
	Result->SetArrayField(TEXT("grid"), {MakeShared<FJsonValueNumber>(Grid.Dims.X), MakeShared<FJsonValueNumber>(Grid.Dims.Y), MakeShared<FJsonValueNumber>(Grid.Dims.Z)});
	Result->SetNumberField(TEXT("insideNodes"), double(Inside));
	Result->SetNumberField(TEXT("strokes"), Strokes.Num());
	Result->SetNumberField(TEXT("vertices"), Mesh.Positions.Num());
	Result->SetNumberField(TEXT("triangles"), Mesh.NumTriangles());
	Result->SetNumberField(TEXT("materialSlots"), Slots);
	if (Paints > 0)
	{
		TArray<TSharedPtr<FJsonValue>> PaintedOut, ReachedOut;
		for (int32 S = 0; S < Strokes.Num(); ++S)
		{
			if (Strokes[S].Stroke.Op != FStroke::EOp::Paint) continue;
			PaintedOut.Add(MakeShared<FJsonValueNumber>(Painted[S]));
			ReachedOut.Add(MakeShared<FJsonValueNumber>(Reached[S]));
		}
		Result->SetArrayField(TEXT("painted"), PaintedOut);
		Result->SetArrayField(TEXT("reached"), ReachedOut);
	}
	Result->SetNumberField(TEXT("mu"), Mu);
	Result->SetNumberField(TEXT("unsmoothed"), Unsmoothed);
	Result->SetNumberField(TEXT("extractedVolume"), RawVolume);
	Result->SetNumberField(TEXT("volume"), FinalVolume);
	Result->SetNumberField(TEXT("volumeChange"), RawVolume != 0.0 ? (FinalVolume - RawVolume) / RawVolume : 0.0);
	Result->SetNumberField(TEXT("laplacianVolumeChange"), RawVolume != 0.0 ? (LaplacianVolume - RawVolume) / RawVolume : 0.0);
	Result->SetArrayField(TEXT("changedAssets"), {MakeShared<FJsonValueString>(Written->GetPathName())});
	Result->SetNumberField(TEXT("seconds"), FPlatformTime::Seconds() - Start);
	const FString Verdict = Failed == 0 ? FString(TEXT("every rule held")) : FString::Printf(TEXT("%d check%s did not hold"), Failed, Failed == 1 ? TEXT("") : TEXT("s"));
	const FString Message = FString::Printf(TEXT("Sculpted %s: %d triangles on a %d x %d x %d grid, %s."), *Written->GetPathName(), Mesh.NumTriangles(), Grid.Dims.X, Grid.Dims.Y, Grid.Dims.Z, *Verdict);
	Self.SendAutomationResponse(Socket, RequestId, true, Message, Result);
	return true;
}
#else
bool HandleCompileSculpt(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Self.SendAutomationError(Socket, RequestId, TEXT("compile_sculpt needs Geometry Script, which this engine lacks"), TEXT("GEOMETRY_SCRIPT_UNAVAILABLE"));
	return true;
}
#endif
} // namespace McpSculpt
