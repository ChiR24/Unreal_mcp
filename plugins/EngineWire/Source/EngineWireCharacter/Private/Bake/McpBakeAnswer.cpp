// Copyright (c) 2025 EngineWire Contributors
// bake_mesh_maps after its inputs are read: the bake and its proof on a worker thread, the textures written, read back
// and answered on the game thread.

#include "Bake/McpBakeWork.h"

#include "Dom/JsonObject.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "EngineWireSubsystem.h"
#include "McpCharJson.h"
#include "McpCharRevision.h"
#include "McpCharWork.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "HAL/PlatformTime.h"
#include "StaticMeshResources.h"
#endif

namespace McpBake
{
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
namespace
{
/** Whether the meshes the bake read are still the objects it read, at the paths it reads them by and at the sizes it
 *  read them at (game thread, from their render data: nothing is copied). OutPath names the first that is not. A mesh
 *  reimported larger, or with more UV layers, is changed before any memory is asked for its copy. */
bool InputsSized(const FBakeWork& W, FString& OutPath)
{
	UStaticMesh* LowAsset = W.LowAsset.Get();
	const FStaticMeshRenderData* LowRender = LowAsset ? LowAsset->GetRenderData() : nullptr;
	const bool bLowSize = LowRender && LowRender->LODResources.Num() > 0 && int32(LowRender->LODResources[0].VertexBuffers.PositionVertexBuffer.GetNumVertices()) == W.Low.Positions.Num() &&
		LowRender->LODResources[0].IndexBuffer.GetNumIndices() == W.Low.Indices.Num();
	UStaticMesh* HighAsset = W.HighAsset.Get();
	OutPath = !LowAsset || LowAsset->GetPathName() != W.LowPath || !bLowSize ? W.LowPath
		: !HighAsset || HighAsset->GetPathName() != W.HighPath || McpCharWork::MeshReadBytes(HighAsset) != W.HighReadBytes ? W.HighPath : FString();
	return OutPath.IsEmpty();
}

/** Whether the meshes InputsSized passed hold what the bake read (game thread): the low mesh value for value, the high
 *  one by its fingerprint. OutPath names the first that changed. */
bool InputsAsRead(const FBakeWork& W, FString& OutPath)
{
	FString Ignored;
	FLow Low;
	if (!ReadLow(W.LowAsset.Get(), Low, Ignored) || Low.Positions != W.Low.Positions || Low.Uvs != W.Low.Uvs || Low.TangentX != W.Low.TangentX
		|| Low.TangentY != W.Low.TangentY || Low.TangentZ != W.Low.TangentZ || Low.Indices != W.Low.Indices)
	{
		OutPath = W.LowPath;
		return false;
	}
	McpSpatial::FMesh High;
	if (!McpSpatialMeshes::ReadStaticMesh(W.HighAsset.Get(), FTransform::Identity, High, Ignored) || McpCharRevision::Fingerprint(High) != W.HighFingerprint)
	{
		OutPath = W.HighPath;
		return false;
	}
	return true;
}

/** What the bake still holds once its worker is done (the low mesh as read, every map's encoded blocks, the proof's
 *  histogram), and OutWriting, what writing the textures adds at most: one map's blocks as a texture's source and a
 *  block read back. */
int64 KeptBytes(const FBakeWork& W, int64& OutWriting)
{
	int64 All = LowTriangleBytes * W.Low.NumTriangles() + int64(sizeof(int64)) * W.Stream.AngleBins.Num(), Largest = 0, Block = 0;
	for (const TArray<TArray<uint8>>& Map : W.Stream.Blocks)
	{
		int64 Sum = 0;
		for (const TArray<uint8>& Tile : Map)
		{
			Sum += Tile.Num();
			Block = FMath::Max<int64>(Block, Tile.Num());
		}
		All += Sum;
		Largest = FMath::Max(Largest, Sum);
	}
	OutWriting = Largest + Block;
	return All;
}
} // namespace

bool RunBake(FBakeWork& W, const McpCharWork::FRun& Run)
{
	Run.Progress(1.0f, TEXT("indexing the high mesh"));
	if (Run.Stopped()) return false;
	W.HighFingerprint = McpCharRevision::Fingerprint(W.HighMesh);
	const FHigh High(W.HighMesh, Run.Flag(), [&Run](int32 Built, int32 Parts)
	{
		Run.Progress(1.0f + 3.0f * Built / Parts, FString::Printf(TEXT("indexing the high mesh, part %d of %d"), Built, Parts));
	});
	W.HighTriangles = High.Indices.Num() / 3;
	W.HighMesh = McpSpatial::FMesh(); // the BVH holds its own copy of what the rays need
	if (Run.Stopped() || !High.Built()) return false;
	if (!BakeStream(W.Low, High, W.Options, W.Tiles, W.MaxNormalDegrees, Run.Flag(), [&Run](float Percent, const FString& Text) { Run.Progress(Percent, Text); }, W.Stream))
		return false;
	Run.Progress(92.0f, TEXT("proving the bake"));
	if (Run.Stopped()) return false;
	W.Rules = Prove(W.Low, W.Stream, W.bRepacked, W.MinCoverage, W.MaxNormalDegrees, W.Result, W.Failed, Run.Flag());
	return !Run.Stopped();
}

void AnswerBake(UEngineWireSubsystem& Self, const FBakeWorkRef& W, const McpCharWork::FRun& Run, const TSharedPtr<FMcpBridgeWebSocket>& Socket)
{
	const FString Repacked = W->bRepacked ? FString::Printf(TEXT(" The repacked low mesh %s was written and saved before the bake, and stays."), *W->LowPath) : FString();
	const FString NotWritten = TEXT("the bake was stopped and no texture was written.") + Repacked;
	if (McpCharWork::Cancelling(Self, Run) || !W->bDone) return McpCharWork::Cancelled(Self, Run, Socket, NotWritten);
	FString Why, Code, ChangedPath;
	// The texture paths again, as they are now: an asset may have been made there while the bake ran.
	if (!CheckTexturePaths(W->Folder, W->Base, W->Options.SlotColors.Num() > 0, Why, Code)) return McpCharWork::Refused(Self, Run, Socket, Why + Repacked, Code, NotWritten);
	// The meshes again: maps proved against a low mesh whose UVs have moved since would be published as a pass. Each is
	// checked by path and size first, copying nothing; then the hold becomes what the bake still needs (what the worker
	// let go is given back): what it keeps, with the two meshes read again beside it, or with the textures written.
	if (!InputsSized(*W, ChangedPath))
		return McpCharWork::Refused(Self, Run, Socket, McpCharRevision::Changed(ChangedPath, TEXT("the bake ran"), *(TEXT("No texture was written.") + Repacked)), TEXT("ASSET_CHANGED"), NotWritten);
	int64 Writing = 0;
	const int64 Kept = KeptBytes(*W, Writing);
	const int64 Reading = LowTriangleBytes * W->Low.NumTriangles() + McpCharWork::MeshReadBytes(W->HighAsset.Get());
	if (!McpCharWork::Need(W->Hold, Kept + FMath::Max(Reading, Writing), TEXT("This bake's check of its meshes"), Why, Code))
		return McpCharWork::Refused(Self, Run, Socket, Why + Repacked, Code, NotWritten);
	const bool bAsRead = InputsAsRead(*W, ChangedPath);
	McpCharWork::Need(W->Hold, Kept + Writing, TEXT("This bake"), Why, Code); // lowered: always fits
	if (!bAsRead)
		return McpCharWork::Refused(Self, Run, Socket, McpCharRevision::Changed(ChangedPath, TEXT("the bake ran"), *(TEXT("No texture was written.") + Repacked)), TEXT("ASSET_CHANGED"), NotWritten);
	// The writes cannot be stopped part way: a cancel accepted before this point writes nothing, one after it is told so.
	if (!McpCharWork::Commit(Self, Run)) return McpCharWork::Cancelled(Self, Run, Socket, NotWritten);
	TArray<UTexture2D*> Textures;
	if (!WriteTextures(W->Stream, W->Folder, W->Base, Textures, Why))
	{
		TArray<FString> Saved;
		for (UTexture2D* T : Textures) Saved.Add(T->GetPathName());
		if (W->bRepacked) Saved.Add(W->LowPath + TEXT(" (the repacked low mesh, saved before the bake)"));
		const FString Listed = Saved.Num() ? FString::Join(Saved, TEXT(", ")) : FString(TEXT("nothing"));
		return McpCharWork::Failed(Self, Run, Socket, FString::Printf(TEXT("%s. Saved by this bake, and left as saved: %s; no later map was written."), *Why, *Listed), TEXT("WRITE_FAILED"));
	}
	int32 Failed = W->Failed;
	ProveStored(W->Rules, Textures.Num(), W->Stream.Tiles, Failed);
	TArray<TSharedPtr<FJsonValue>> Changed;
	TSharedPtr<FJsonObject> ByMap = MakeShared<FJsonObject>();
	for (UTexture2D* T : Textures)
	{
		Changed.Add(MakeShared<FJsonValueString>(T->GetPathName()));
		ByMap->SetStringField(T->GetName().RightChop(W->Base.Len() + 3), T->GetPathName());
	}
	if (W->bRepacked) Changed.Add(MakeShared<FJsonValueString>(W->LowPath));
	const TSharedPtr<FJsonObject>& Result = W->Result;
	Result->SetStringField(TEXT("verdict"), Failed == 0 ? TEXT("pass") : TEXT("fail"));
	Result->SetNumberField(TEXT("failed"), Failed);
	Result->SetObjectField(TEXT("rules"), W->Rules);
	Result->SetObjectField(TEXT("textures"), ByMap);
	Result->SetNumberField(TEXT("tiles"), W->Tiles);
	Result->SetNumberField(TEXT("resolution"), W->Options.Resolution);
	Result->SetNumberField(TEXT("heightRange"), W->Stream.HeightRange);
	Result->SetNumberField(TEXT("curvatureScale"), W->Stream.CurvatureScale);
	Result->SetNumberField(TEXT("front"), W->Options.Front);
	Result->SetNumberField(TEXT("rear"), W->Options.Rear);
	Result->SetNumberField(TEXT("highTriangles"), W->HighTriangles);
	Result->SetNumberField(TEXT("lowTriangles"), W->Low.NumTriangles());
	Result->SetStringField(TEXT("lowMeshPath"), W->LowPath);
	Result->SetArrayField(TEXT("changedAssets"), Changed);
	Result->SetNumberField(TEXT("seconds"), FPlatformTime::Seconds() - W->Start);
	const FString Verdict = Failed == 0 ? FString(TEXT("every rule held")) : FString::Printf(TEXT("%d check%s did not hold"), Failed, Failed == 1 ? TEXT("") : TEXT("s"));
	McpCharWork::End(Self, Run);
	Self.SendAutomationResponse(Socket, Run.RequestId, true, FString::Printf(TEXT("Baked %d maps of %s onto %s over %d UDIM tile(s) at %d, %s."), Textures.Num(), *W->HighName, *W->LowName,
		W->Tiles, W->Options.Resolution, *Verdict), Result);
}
#endif
} // namespace McpBake
