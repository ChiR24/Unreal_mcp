// Copyright (c) 2025 EngineWire Contributors
// manage_geometry compile_sculpt. The strokes, the source mesh and the grid are settled on the game thread; the sculpt
// runs on a worker thread (RunSculpt); the asset is written, read back and answered on the game thread.

#include "Sculpt/McpSculptRequest.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "EngineWireSubsystem.h"
#include "McpCharJson.h"
#include "McpCharWork.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Engine/StaticMesh.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInterface.h"
#include "UObject/Package.h"
#endif

namespace McpSculpt
{
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
namespace
{
using FScWorkRef = TSharedRef<FSculptWork, ESPMode::ThreadSafe>;

/** Whether the sculpt may write its asset: not its source, and nothing there but a static mesh (replaced in place). */
bool ScCheckOutput(const FSculptWork& W, const UObject* Source, FString& Why, FString& Code)
{
	if (McpCharWork::ReadsFrom(W.AssetPath, MakeArrayView(&W.SourcePackage, 1), Why, Code)) return false;
	UObject* Existing = nullptr;
	return McpCheckOwnOutputPath(W.AssetPath, UStaticMesh::StaticClass(), Source, Existing, Why, Code);
}

/** Game thread, after the sculpt: the asset written, read back as stored and answered. */
void ScAnswer(UEngineWireSubsystem& Self, const FScWorkRef& W, const McpCharWork::FRun& Run, const TSharedPtr<FMcpBridgeWebSocket>& Socket, double Start)
{
	if (Run.Stopped()) return McpCharWork::Cancelled(Self, Run, Socket, TEXT("the sculpt was not finished and nothing was written."));
	if (!W->bOk) return McpCharWork::Failed(Self, Run, Socket, W->Why, W->Code);
	FString Why, Code;
	// The output again, as it is now: the asset there may have changed while the sculpt ran.
	if (!ScCheckOutput(*W, nullptr, Why, Code)) return McpCharWork::Failed(Self, Run, Socket, Why, Code);
	int32 Slots = 1;
	for (const int32 G : W->Mesh.TriGroups) Slots = FMath::Max(Slots, G + 1);
	TArray<UMaterialInterface*> Materials;
	Materials.Init(nullptr, Slots);
	for (int32 I = 0; I < W->SourceMaterials.Num() && I < Slots; ++I) Materials[I] = W->SourceMaterials[I].Get();
	UStaticMesh* Written = McpWriteStaticMesh(W->Mesh, Materials, W->AssetPath, FVector::ZeroVector, W->Collision, Code, Why);
	if (!Written) return McpCharWork::Failed(Self, Run, Socket, Why, Code);
	// stored: the asset as the engine built it is still the closed solid that was proved.
	McpSpatial::FMesh Stored;
	if (!McpSpatialMeshes::ReadStaticMesh(Written, FTransform::Identity, Stored, Why))
	{
		return McpCharWork::Failed(Self, Run, Socket, FString::Printf(TEXT("%s was written but could not be read back: %s"), *Written->GetPathName(), *Why), TEXT("READ_BACK_FAILED"));
	}
	const McpSpatial::FTopology StoredTop = McpSpatialMeshes::SurfaceTopology(Stored, false);
	const double FinalVolume = W->FinalVolume;
	const bool bStored = StoredTop.bManifold && FMath::Abs(StoredTop.Volume - FinalVolume) <= 1e-4 * FMath::Abs(FinalVolume) && StoredTop.Triangles == W->Mesh.NumTriangles();
	const int32 Failed = W->Failed + (bStored ? 0 : 1);
	W->Rules->SetObjectField(TEXT("stored"), McpCharJson::Rule(1, bStored ? 0 : 1, FString::Printf(TEXT("read back: %d triangles, manifold %s, volume %.6g against %.6g"), StoredTop.Triangles,
		StoredTop.bManifold ? TEXT("yes") : TEXT("no"), StoredTop.Volume, FinalVolume)));
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("assetPath"), Written->GetPathName());
	Result->SetStringField(TEXT("verdict"), Failed == 0 ? TEXT("pass") : TEXT("fail"));
	Result->SetNumberField(TEXT("failed"), Failed);
	Result->SetObjectField(TEXT("rules"), W->Rules);
	Result->SetNumberField(TEXT("voxelSize"), W->Voxel);
	const FIntVector Dims = W->Grid.Dims;
	Result->SetArrayField(TEXT("grid"), {MakeShared<FJsonValueNumber>(Dims.X), MakeShared<FJsonValueNumber>(Dims.Y), MakeShared<FJsonValueNumber>(Dims.Z)});
	Result->SetNumberField(TEXT("insideNodes"), double(W->Inside));
	Result->SetNumberField(TEXT("strokes"), W->Strokes.Num());
	Result->SetNumberField(TEXT("vertices"), W->Mesh.Positions.Num());
	Result->SetNumberField(TEXT("triangles"), W->Mesh.NumTriangles());
	Result->SetNumberField(TEXT("materialSlots"), Slots);
	if (W->Paints > 0)
	{
		TArray<TSharedPtr<FJsonValue>> PaintedOut, ReachedOut;
		for (int32 S = 0; S < W->Strokes.Num(); ++S)
		{
			if (W->Strokes[S].Stroke.Op != FStroke::EOp::Paint) continue;
			PaintedOut.Add(MakeShared<FJsonValueNumber>(W->Painted[S]));
			ReachedOut.Add(MakeShared<FJsonValueNumber>(W->Reached[S]));
		}
		Result->SetArrayField(TEXT("painted"), PaintedOut);
		Result->SetArrayField(TEXT("reached"), ReachedOut);
	}
	const double RawVolume = W->RawVolume;
	Result->SetNumberField(TEXT("mu"), W->Mu);
	Result->SetNumberField(TEXT("unsmoothed"), W->Unsmoothed);
	Result->SetNumberField(TEXT("extractedVolume"), RawVolume);
	Result->SetNumberField(TEXT("volume"), FinalVolume);
	Result->SetNumberField(TEXT("volumeChange"), RawVolume != 0.0 ? (FinalVolume - RawVolume) / RawVolume : 0.0);
	Result->SetNumberField(TEXT("laplacianVolumeChange"), RawVolume != 0.0 ? (W->LaplacianVolume - RawVolume) / RawVolume : 0.0);
	Result->SetArrayField(TEXT("changedAssets"), {MakeShared<FJsonValueString>(Written->GetPathName())});
	Result->SetNumberField(TEXT("seconds"), FPlatformTime::Seconds() - Start);
	const FString Verdict = Failed == 0 ? FString(TEXT("every rule held")) : FString::Printf(TEXT("%d check%s did not hold"), Failed, Failed == 1 ? TEXT("") : TEXT("s"));
	McpCharWork::End(Self, Run);
	Self.SendAutomationResponse(Socket, Run.RequestId, true,
		FString::Printf(TEXT("Sculpted %s: %d triangles on a %d x %d x %d grid, %s."), *Written->GetPathName(), W->Mesh.NumTriangles(), Dims.X, Dims.Y, Dims.Z, *Verdict), Result);
}
} // namespace

bool HandleCompileSculpt(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const double Start = FPlatformTime::Seconds();
	const FScWorkRef W = MakeShared<FSculptWork, ESPMode::ThreadSafe>();
	FString Why, Code;
	auto Fail = [&](const FString& Message, const FString& ErrorCode)
	{
		Self.SendAutomationError(Socket, RequestId, Message, ErrorCode);
		return true;
	};
	if (!ReadStrokes(Payload, W->Strokes, Why)) return Fail(Why, TEXT("INVALID_ARGUMENT"));
	if (!McpCharJson::OutputPath(Payload, TEXT("/Game/GeneratedMeshes/"), TEXT("SM_Sculpt"), W->AssetPath, Why)) return Fail(Why, TEXT("INVALID_PATH"));
	UStaticMesh* SourceAsset = nullptr;
	const FString SourcePath = McpCharJson::String(Payload, TEXT("meshPath"), TEXT(""));
	if (!SourcePath.IsEmpty())
	{
		SourceAsset = Cast<UStaticMesh>(McpLoadAsset(SanitizeProjectRelativePath(SourcePath)));
		if (!SourceAsset) return Fail(FString::Printf(TEXT("No static mesh at '%s'."), *SourcePath), TEXT("ASSET_NOT_FOUND"));
		W->SourcePackage = SourceAsset->GetOutermost()->GetName();
	}
	// A static mesh there is replaced in place; the source itself, or any other asset there, is refused before the
	// sculpt runs.
	if (!ScCheckOutput(*W, SourceAsset, Why, Code)) return Fail(Why, Code);
	W->Collision = McpCharJson::String(Payload, TEXT("collision"), TEXT("none")).ToLower();
	if (W->Collision != TEXT("box") && W->Collision != TEXT("complex") && W->Collision != TEXT("none"))
		return Fail(FString::Printf(TEXT("collision '%s' is not box, complex or none"), *W->Collision), TEXT("INVALID_ARGUMENT"));
	if (SourceAsset)
	{
		if (!McpSpatialMeshes::ReadStaticMesh(SourceAsset, FTransform::Identity, W->Source, Why)) return Fail(Why, TEXT("READ_FAILED"));
		for (const FStaticMaterial& Slot : SourceAsset->GetStaticMaterials())
		{
			UMaterialInterface* Material = Slot.MaterialInterface;
			W->SourceMaterials.Add(Material);
		}
	}
	for (const FVector3d& P : W->Source.Positions) W->Box += P;
	double MaxBlend = 0.0, MaxInflate = 0.0;
	bool bAdds = W->Source.NumTriangles() > 0;
	for (const FStrokeSpec& S : W->Strokes)
	{
		if (S.Stroke.Op != FStroke::EOp::Carve && S.Stroke.Op != FStroke::EOp::Paint) W->Box += S.Stroke.Bounds();
		bAdds |= S.Stroke.Op == FStroke::EOp::Add;
		MaxBlend = FMath::Max(MaxBlend, S.Stroke.Blend);
		if (S.Stroke.Op == FStroke::EOp::Inflate) MaxInflate = FMath::Max(MaxInflate, FMath::Abs(S.Stroke.Amount));
	}
	if (!bAdds) return Fail(TEXT("Nothing to sculpt: give meshPath (a static mesh to solidify) or at least one add stroke."), TEXT("INVALID_ARGUMENT"));
	const double Longest = W->Box.GetSize().GetMax();
	const int32 Resolution = int32(McpCharJson::Number(Payload, TEXT("resolution"), 128, 16, 384));
	W->Voxel = McpCharJson::Number(Payload, TEXT("voxelSize"), Longest / Resolution, 1e-3, 1e5);
	// The narrow band holds the true distance three voxels out, past the widest blend, so smooth unions see true values,
	// and past the deepest inflate: a node clamped at the band, lowered by the inflate, must stay on its own side.
	W->Band = FMath::Max3(3.0 * W->Voxel, MaxBlend + 2.0 * W->Voxel, MaxInflate + 2.0 * W->Voxel);
	W->Pad = FMath::CeilToInt32(W->Band / W->Voxel) + 1;
	const FVector3d Cells = W->Box.GetSize() / W->Voxel + FVector3d(2 * W->Pad + 1);
	if (Cells.GetMax() > 512 || Cells.X * Cells.Y * Cells.Z > 64e6)
		return Fail(FString::Printf(TEXT("A %.0f x %.0f x %.0f grid is too large (512 per side, 64 million nodes): raise voxelSize or lower resolution."), Cells.X, Cells.Y, Cells.Z), TEXT("GRID_TOO_LARGE"));
	W->Iterations = int32(McpCharJson::Number(Payload, TEXT("smoothIterations"), 10, 0, 500));
	W->Lambda = McpCharJson::Number(Payload, TEXT("lambda"), 0.5, 0.01, 1.0);
	const double PassBand = McpCharJson::Number(Payload, TEXT("passBand"), 0.1, 0.01, 1.0 / W->Lambda - 0.01);
	W->Mu = TaubinMu(W->Lambda, PassBand);
	if (TaubinHighGain(W->Lambda, W->Mu) > 1.0)
		return Fail(FString::Printf(TEXT("lambda %g with passBand %g gives mu %g, whose steps grow the finest wrinkles %.3f times each (|(1 - 2 lambda)(1 - 2 mu)| must be at most 1): lower lambda or passBand."),
			W->Lambda, PassBand, W->Mu, TaubinHighGain(W->Lambda, W->Mu)), TEXT("INVALID_ARGUMENT"));
	const double Growth = FMath::Pow(TaubinPeakGain(W->Lambda, W->Mu), double(W->Iterations));
	if (Growth > MaxTaubinGrowth)
		return Fail(FString::Printf(TEXT("lambda %g with passBand %g over %d steps would grow the surface's waves near the pass band %.3g times (at most %g): lower passBand or smoothIterations."),
			W->Lambda, PassBand, W->Iterations, Growth, MaxTaubinGrowth), TEXT("INVALID_ARGUMENT"));
	W->Tolerance = McpCharJson::Number(Payload, TEXT("tolerance"), W->Voxel, 1e-6, 1e5);
	W->MaxVolumeChange = McpCharJson::Number(Payload, TEXT("maxVolumeChange"), 0.01, 0.0, 1.0);
	const McpCharWork::FRun Run = McpCharWork::Begin(Self, RequestId, TEXT("manage_geometry compile_sculpt"));
	McpCharWork::Then(Run, [W, Run]() { W->bOk = RunSculpt(*W, Run); }, [W, Run, Socket, Start](UEngineWireSubsystem& Owner) { ScAnswer(Owner, W, Run, Socket, Start); });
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
