// Copyright (c) 2025 EngineWire Contributors
// manage_geometry compile_sculpt. The strokes, the source mesh and the grid are settled on the game thread; the sculpt
// runs on a worker thread (RunSculpt); the asset is written, read back and answered on the game thread.

#include "Sculpt/McpSculptRequest.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "EngineWireSubsystem.h"
#include "McpCharJson.h"
#include "McpCharWork.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Engine/StaticMesh.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInterface.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#endif

namespace McpSculpt
{
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
namespace
{
using FScWorkRef = TSharedRef<FSculptWork, ESPMode::ThreadSafe>;
/** The source's materials, held from the read to the write by the game thread's part alone. */
using FScMaterials = TSharedRef<TArray<TStrongObjectPtr<UMaterialInterface>>>;

/** Whether the sculpt may write its asset: not its source, and nothing there but a static mesh (replaced in place). */
bool ScCheckOutput(const FSculptWork& W, const UObject* Source, FString& Why, FString& Code)
{
	if (McpCharWork::ReadsFrom(W.AssetPath, MakeArrayView(&W.SourcePackage, 1), Why, Code)) return false;
	UObject* Existing = nullptr;
	return McpCheckOwnOutputPath(W.AssetPath, UStaticMesh::StaticClass(), Source, Existing, Why, Code);
}

/** Game thread, after the sculpt: the asset written, read back as stored and answered. */
void ScAnswer(UEngineWireSubsystem& Self, const FScWorkRef& W, const FScMaterials& SourceMaterials, const McpCharWork::FRun& Run, const TSharedPtr<FMcpBridgeWebSocket>& Socket, double Start)
{
	const TCHAR* NotWritten = TEXT("the sculpt was not finished and nothing was written.");
	if (McpCharWork::Cancelling(Self, Run)) return McpCharWork::Cancelled(Self, Run, Socket, NotWritten);
	if (!W->bOk) return McpCharWork::Refused(Self, Run, Socket, W->Why, W->Code);
	FString Why, Code;
	// The output again, as it is now: the asset there may have changed while the sculpt ran.
	// The source by its package as named and by the asset itself, wherever it went while the sculpt ran.
	if (!ScCheckOutput(*W, W->SourceAsset.Get(), Why, Code)) return McpCharWork::Refused(Self, Run, Socket, Why, Code);
	int32 Slots = 1;
	for (const int32 G : W->Mesh.TriGroups) Slots = FMath::Max(Slots, G + 1);
	TArray<UMaterialInterface*> Materials;
	Materials.Init(nullptr, Slots);
	for (int32 I = 0; I < SourceMaterials->Num() && I < Slots; ++I) Materials[I] = (*SourceMaterials)[I].Get();
	if (!McpCharWork::PutMaterials(W->MaterialPaths, Materials, Why)) return McpCharWork::Refused(Self, Run, Socket, Why, TEXT("ASSET_NOT_FOUND"));
	// The write cannot be stopped part way: a cancel accepted before this point writes nothing, one after it is told so.
	if (!McpCharWork::Commit(Self, Run)) return McpCharWork::Cancelled(Self, Run, Socket, NotWritten);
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
	Result->SetNumberField(TEXT("materialSlots"), Materials.Num());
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
	W->MaterialPaths = McpHandlerUtils::GetStringArrayField(Payload, TEXT("materials"));
	TArray<UMaterialInterface*> Asked;
	if (!McpCharWork::PutMaterials(W->MaterialPaths, Asked, Why)) return Fail(Why, TEXT("ASSET_NOT_FOUND"));
	UStaticMesh* SourceAsset = nullptr;
	const FString SourcePath = McpCharJson::String(Payload, TEXT("meshPath"), TEXT(""));
	if (!SourcePath.IsEmpty())
	{
		SourceAsset = Cast<UStaticMesh>(McpLoadAsset(SanitizeProjectRelativePath(SourcePath)));
		if (!SourceAsset) return Fail(FString::Printf(TEXT("No static mesh at '%s'."), *SourcePath), TEXT("ASSET_NOT_FOUND"));
		W->SourcePackage = SourceAsset->GetOutermost()->GetName();
		W->SourceAsset = SourceAsset;
	}
	// A static mesh there is replaced in place; the source itself, or any other asset there, is refused before the
	// sculpt runs.
	if (!ScCheckOutput(*W, SourceAsset, Why, Code)) return Fail(Why, Code);
	W->Collision = McpCharJson::String(Payload, TEXT("collision"), TEXT("none")).ToLower();
	if (W->Collision != TEXT("box") && W->Collision != TEXT("complex") && W->Collision != TEXT("none"))
		return Fail(FString::Printf(TEXT("collision '%s' is not box, complex or none"), *W->Collision), TEXT("INVALID_ARGUMENT"));
	const FScMaterials SourceMaterials = MakeShared<TArray<TStrongObjectPtr<UMaterialInterface>>>();
	// The memory the sculpt holds is taken before its source is read (MEMORY_BUSY while other compiles hold it): as the
	// source's render data gives it, then as read, then with the grid once it is sized.
	auto Need = [&W, &Why, &Code](int64 Bytes) { return McpCharWork::Need(W->Hold, Bytes, TEXT("This sculpt"), Why, Code); };
	if (SourceAsset)
	{
		if (!Need(McpCharWork::MeshReadBytes(SourceAsset))) return Fail(Why, Code);
		if (!McpSpatialMeshes::ReadStaticMesh(SourceAsset, FTransform::Identity, W->Source, Why)) return Fail(Why, TEXT("READ_FAILED"));
		if (!Need(McpCharWork::MeshBytes(W->Source))) return Fail(Why, Code);
		for (const FStaticMaterial& Slot : SourceAsset->GetStaticMaterials()) SourceMaterials->Emplace(Slot.MaterialInterface);
	}
	for (const FVector3d& P : W->Source.Positions) W->Box += P;
	double MaxBlend = 0.0;
	bool bAdds = W->Source.NumTriangles() > 0;
	TArray<FBox3d> Reach;
	for (const FStrokeSpec& S : W->Strokes)
	{
		Reach.Add(S.Stroke.Bounds());
		if (S.Stroke.Op != FStroke::EOp::Carve && S.Stroke.Op != FStroke::EOp::Paint) W->Box += Reach.Last();
		bAdds |= S.Stroke.Op == FStroke::EOp::Add;
		MaxBlend = FMath::Max(MaxBlend, S.Stroke.Blend);
	}
	// Inflate strokes that overlap move one node by the sum of their amounts. The strokes reaching a node all reach
	// within each other's bounds, so the largest sum over a stroke and those whose bounds meet its own bounds every
	// node's total.
	double MaxInflate = 0.0;
	for (int32 A = 0; A < W->Strokes.Num(); ++A)
	{
		if (W->Strokes[A].Stroke.Op != FStroke::EOp::Inflate) continue;
		double Sum = 0.0;
		for (int32 B = 0; B < W->Strokes.Num(); ++B)
		{
			if (W->Strokes[B].Stroke.Op == FStroke::EOp::Inflate && Reach[A].Intersect(Reach[B])) Sum += FMath::Abs(W->Strokes[B].Stroke.Amount);
		}
		MaxInflate = FMath::Max(MaxInflate, Sum);
	}
	if (!bAdds) return Fail(TEXT("Nothing to sculpt: give meshPath (a static mesh to solidify) or at least one add stroke."), TEXT("INVALID_ARGUMENT"));
	const double Longest = W->Box.GetSize().GetMax();
	const int32 Resolution = int32(McpCharJson::Number(Payload, TEXT("resolution"), 128, 16, 384));
	W->Voxel = McpCharJson::Number(Payload, TEXT("voxelSize"), Longest / Resolution, 1e-3, 1e5);
	// The narrow band holds the true distance three voxels out, and past the widest blend once every inflate that can
	// reach a node has moved it: a node clamped at the band stays on its own side, and smooth unions after the inflates
	// still see true values.
	W->Band = FMath::Max(3.0 * W->Voxel, MaxBlend + MaxInflate + 2.0 * W->Voxel);
	// The nodes the grid allocates, each axis rounded up as FGrid::DimsFor does, worked out in doubles: a side past 512
	// (or not finite) is refused before any count is narrowed to an integer.
	const double PadVoxels = FMath::CeilToDouble(W->Band / W->Voxel) + 1.0;
	const FVector3d Extent = W->Box.GetSize();
	const FVector3d Across(FMath::CeilToDouble(Extent.X / W->Voxel) + 2.0 * PadVoxels + 1.0, FMath::CeilToDouble(Extent.Y / W->Voxel) + 2.0 * PadVoxels + 1.0,
		FMath::CeilToDouble(Extent.Z / W->Voxel) + 2.0 * PadVoxels + 1.0);
	const bool bSides = FMath::IsFinite(Across.X) && FMath::IsFinite(Across.Y) && FMath::IsFinite(Across.Z) && Across.GetMax() <= 512.0;
	const int64 Nodes = bSides ? int64(Across.X) * int64(Across.Y) * int64(Across.Z) : 0;
	if (!bSides || Nodes > 64000000)
		return Fail(FString::Printf(TEXT("A %.0f x %.0f x %.0f grid is too large (512 per side, 64 million nodes): raise voxelSize or lower resolution."), FMath::Min(Across.X, 1e18), FMath::Min(Across.Y, 1e18),
			FMath::Min(Across.Z, 1e18)), TEXT("GRID_TOO_LARGE"));
	W->Pad = int32(PadVoxels);
	W->Iterations = int32(McpCharJson::Number(Payload, TEXT("smoothIterations"), 10, 0, 500));
	W->Lambda = McpCharJson::Number(Payload, TEXT("lambda"), 0.5, 0.01, 1.0);
	const double PassBand = McpCharJson::Number(Payload, TEXT("passBand"), 0.1, 0.01, 1.0 / W->Lambda - 0.01);
	W->Mu = TaubinMu(W->Lambda, PassBand);
	// The filter's gains, checked only when it runs: no step is taken with smoothIterations 0.
	if (W->Iterations > 0 && TaubinHighGain(W->Lambda, W->Mu) > 1.0)
		return Fail(FString::Printf(TEXT("lambda %g with passBand %g gives mu %g, whose steps grow the finest wrinkles %.3f times each (|(1 - 2 lambda)(1 - 2 mu)| must be at most 1): lower lambda or passBand."),
			W->Lambda, PassBand, W->Mu, TaubinHighGain(W->Lambda, W->Mu)), TEXT("INVALID_ARGUMENT"));
	const double Growth = W->Iterations > 0 ? FMath::Pow(TaubinPeakGain(W->Lambda, W->Mu), double(W->Iterations)) : 1.0;
	if (Growth > MaxTaubinGrowth)
		return Fail(FString::Printf(TEXT("lambda %g with passBand %g over %d steps would grow the surface's waves near the pass band %.3g times (at most %g): lower passBand or smoothIterations."),
			W->Lambda, PassBand, W->Iterations, Growth, MaxTaubinGrowth), TEXT("INVALID_ARGUMENT"));
	W->Tolerance = McpCharJson::Number(Payload, TEXT("tolerance"), W->Voxel, 1e-6, 1e5);
	W->MaxVolumeChange = McpCharJson::Number(Payload, TEXT("maxVolumeChange"), 0.01, 0.0, 1.0);
	// What the sculpt holds before its surface: the source and its winding tree, the field (4 bytes a node) and, while a
	// source is solidified, one batch of nodes and winding numbers (32 bytes each). The surface is asked for once its
	// triangles are counted, before it is built (RunSculpt).
	const int64 SourceTriangles = W->Source.NumTriangles();
	W->HeldBeforeSurface = McpCharWork::MeshBytes(W->Source) + SourceTriangles * WindingTreeBytes + Nodes * 4 +
		(SourceTriangles > 0 ? FMath::Min(Nodes, SolidifyBatchNodes) * 32 : 0);
	if (!Need(W->HeldBeforeSurface)) return Fail(Why, Code);
	const McpCharWork::FRun Run = McpCharWork::Begin(Self, RequestId, TEXT("manage_geometry compile_sculpt"));
	if (!McpCharWork::Then(Run, [W, Run]() { W->bOk = RunSculpt(*W, Run); },
			[W, SourceMaterials, Run, Socket, Start](UEngineWireSubsystem& Owner) { ScAnswer(Owner, W, SourceMaterials, Run, Socket, Start); }))
	{
		McpCharWork::Refused(Self, Run, Socket, FString::Printf(TEXT("The sculpt did not start: %s. Nothing was written."), McpCharWork::NoWorker()), TEXT("WORKER_UNAVAILABLE"));
	}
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
