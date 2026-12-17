// Copyright (c) 2025 EngineWire Contributors
// bake_mesh_maps after its inputs are read: the bake and its proof on a worker thread, the textures written, read back
// and answered on the game thread.

#include "Bake/McpBakeWork.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "McpCharJson.h"
#include "McpCharRevision.h"
#include "McpCharWork.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "HAL/PlatformTime.h"
#endif

namespace McpBake
{
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
namespace
{
/** Whether the meshes the bake read are still as it read them (game thread): the low mesh value for value, the high
 *  one by its fingerprint. OutPath names the first that changed or is gone. */
bool InputsAsRead(const FBakeWork& W, FString& OutPath)
{
	FString Ignored;
	FLow Low;
	// Each by the object baked, still at the path the bake reads it by (a mesh renamed away, or another put at its path,
	// is not the one baked), and by its geometry.
	UStaticMesh* LowAsset = W.LowAsset.Get();
	if (!LowAsset || LowAsset->GetPathName() != W.LowPath || !ReadLow(LowAsset, Low, Ignored) || Low.Positions != W.Low.Positions || Low.Uvs != W.Low.Uvs || Low.TangentX != W.Low.TangentX
		|| Low.TangentY != W.Low.TangentY || Low.TangentZ != W.Low.TangentZ || Low.Indices != W.Low.Indices)
	{
		OutPath = W.LowPath;
		return false;
	}
	McpSpatial::FMesh High;
	UStaticMesh* HighAsset = W.HighAsset.Get();
	if (!HighAsset || HighAsset->GetPathName() != W.HighPath || !McpSpatialMeshes::ReadStaticMesh(HighAsset, FTransform::Identity, High, Ignored) || McpCharRevision::Fingerprint(High) != W.HighFingerprint)
	{
		OutPath = W.HighPath;
		return false;
	}
	return true;
}
} // namespace

bool RunBake(FBakeWork& W, const McpCharWork::FRun& Run)
{
	Run.Progress(1.0f, TEXT("indexing the high mesh"));
	W.HighFingerprint = McpCharRevision::Fingerprint(W.HighMesh);
	const FHigh High(W.HighMesh);
	W.HighTriangles = High.Indices.Num() / 3;
	W.HighMesh = McpSpatial::FMesh(); // the BVH holds its own copy of what the rays need
	if (Run.Stopped()) return false;
	if (!BakeStream(W.Low, High, W.Options, W.Tiles, W.MaxNormalDegrees, Run.Flag(), [&Run](float Percent, const FString& Text) { Run.Progress(Percent, Text); }, W.Stream))
		return false;
	Run.Progress(92.0f, TEXT("proving the bake"));
	W.Rules = Prove(W.Low, W.Stream, W.bRepacked, W.MinCoverage, W.MaxNormalDegrees, W.Result, W.Failed);
	return !Run.Stopped();
}

void AnswerBake(UEngineWireSubsystem& Self, const FBakeWorkRef& W, const McpCharWork::FRun& Run, const TSharedPtr<FMcpBridgeWebSocket>& Socket)
{
	const FString Repacked = W->bRepacked ? FString::Printf(TEXT(" The repacked low mesh %s was written and saved before the bake, and stays."), *W->LowPath) : FString();
	const FString NotWritten = TEXT("the bake was stopped and no texture was written.") + Repacked;
	if (McpCharWork::Cancelling(Self, Run) || !W->bDone) return McpCharWork::Cancelled(Self, Run, Socket, NotWritten);
	FString Why, Code, ChangedPath;
	// The texture paths again, as they are now: an asset may have been made there while the bake ran.
	if (!CheckTexturePaths(W->Folder, W->Base, W->Options.SlotColors.Num() > 0, Why, Code)) return McpCharWork::Failed(Self, Run, Socket, Why + Repacked, Code);
	// The meshes again: maps proved against a low mesh whose UVs have moved since would be published as a pass.
	if (!InputsAsRead(*W, ChangedPath))
		return McpCharWork::Failed(Self, Run, Socket, McpCharRevision::Changed(ChangedPath, TEXT("the bake ran"), *(TEXT("No texture was written.") + Repacked)), TEXT("ASSET_CHANGED"));
	// The writes cannot be stopped part way: a cancel accepted before this point writes nothing, one after it is told so.
	if (!McpCharWork::Commit(Self, Run)) return McpCharWork::Cancelled(Self, Run, Socket, NotWritten);
	TArray<UTexture2D*> Textures;
	int32 Bad = 0;
	if (!WriteTextures(W->Stream, W->Folder, W->Base, Textures, Bad, Why)) return McpCharWork::Failed(Self, Run, Socket, Why, TEXT("WRITE_FAILED"));
	int32 Failed = W->Failed;
	ProveStored(W->Rules, Textures.Num(), Bad, W->Stream.Tiles, Failed);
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
