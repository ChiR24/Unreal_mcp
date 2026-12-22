// Copyright (c) 2025 EngineWire Contributors
// manage_geometry bake_mesh_maps. Its meshes, options and outputs are read and checked on the game thread (the low mesh
// repacked and written there when asked); the bake runs on a worker thread (RunBake); the textures are written, read
// back and answered on the game thread (AnswerBake).

#include "Bake/McpBakeWork.h"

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
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#endif

namespace McpBake
{
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
namespace
{
/** Why a bake of Tiles tiles is refused for memory (BUDGET_EXCEEDED), before anything is baked or written; empty when it fits. */
FString BakeOverBudget(const FOptions& O, int32 Tiles)
{
	const int64 Bytes = BakeBytes(O.Resolution, Tiles, O.SlotColors.Num() > 0, O.CurvatureScale > 0.0);
	if (Bytes <= MaxBakeBytes) return FString();
	return FString::Printf(TEXT("A bake of %d tile(s) at %d x %d would hold about %.1f GB while it runs (one tile's working maps, every tile's encoded maps, a texture as it is written); a bake is held to %.0f GB: lower resolution or tiles. Nothing was baked or written."),
		Tiles, O.Resolution, O.Resolution, double(Bytes) / double(1 << 30), double(MaxBakeBytes) / double(1 << 30));
}
} // namespace

bool HandleBakeMeshMaps(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FBakeWorkRef W = MakeShared<FBakeWork, ESPMode::ThreadSafe>();
	W->Start = FPlatformTime::Seconds();
	FString Why, Code;
	auto Fail = [&](const FString& Message, const FString& ErrorCode)
	{
		Self.SendAutomationError(Socket, RequestId, Message, ErrorCode);
		return true;
	};
	auto Load = [&](const TCHAR* Field) { return Cast<UStaticMesh>(McpLoadAsset(SanitizeProjectRelativePath(McpCharJson::String(Payload, Field, TEXT(""))))); };
	UStaticMesh* Low = Load(TEXT("lowMeshPath"));
	UStaticMesh* HighAsset = Load(TEXT("highMeshPath"));
	if (!Low || !HighAsset) return Fail(FString::Printf(TEXT("No static mesh at %s '%s'."), Low ? TEXT("highMeshPath") : TEXT("lowMeshPath"), *McpCharJson::String(Payload, Low ? TEXT("highMeshPath") : TEXT("lowMeshPath"), TEXT(""))), TEXT("ASSET_NOT_FOUND"));
	FString& Folder = W->Folder;
	Folder = McpCharJson::String(Payload, TEXT("outputPath"), TEXT("/Game/Baked"));
	Folder.RemoveFromEnd(TEXT("/"));
	if (!Folder.StartsWith(TEXT("/Game/")) || !FPackageName::IsValidLongPackageName(Folder))
		return Fail(FString::Printf(TEXT("outputPath %s is not a folder under /Game: baked maps are written to the project"), *Folder), TEXT("INVALID_PATH"));
	const FString Base = W->Base = McpCharJson::String(Payload, TEXT("name"), *Low->GetName().Replace(TEXT("SM_"), TEXT("")));
	if (Base.IsEmpty() || Base.Len() > 64 || Base.Contains(TEXT("/")) || Base.Contains(TEXT(".")) || Base.Contains(TEXT(" "))) return Fail(FString::Printf(TEXT("name '%s' is not a plain asset name"), *Base), TEXT("INVALID_ARGUMENT"));
	// The memory the bake holds is taken before its inputs are read (MEMORY_BUSY while other compiles hold it): as the
	// meshes' render data gives it, then with the high mesh as read, then with the maps once its tiles are known.
	auto Need = [&W, &Why, &Code](int64 Bytes) { return McpCharWork::Need(W->Hold, Bytes, TEXT("This bake"), Why, Code); };
	// The low mesh as the bake reads it: its render data's LOD 0, or with repack the mesh written from what the read
	// copies (MeshReadTriangles).
	W->bRepacked = McpCharJson::Flag(Payload, TEXT("repack"), true);
	const int64 LowHeld = LowTriangleBytes * (W->bRepacked ? McpCharWork::MeshReadTriangles(Low) : int64(FMath::Max(0, Low->GetNumTriangles(0))));
	if (!Need(McpCharWork::MeshReadBytes(HighAsset) + HighRayBytes * McpCharWork::MeshReadTriangles(HighAsset) + LowHeld)) return Fail(Why, Code);
	// The high mesh is read here; its BVH and curvature are built on the worker.
	if (!McpSpatialMeshes::ReadStaticMesh(HighAsset, FTransform::Identity, W->HighMesh, Why)) return Fail(Why, TEXT("READ_FAILED"));
	const int64 InputsHeld = McpCharWork::MeshBytes(W->HighMesh) + HighRayBytes * W->HighMesh.NumTriangles() + LowHeld;
	if (!Need(InputsHeld)) return Fail(Why, Code);
	FBox3d HighBox(ForceInit);
	for (const FVector3d& P : W->HighMesh.Positions) HighBox += P;
	const double Diagonal = HighBox.GetSize().Size();
	FOptions& O = W->Options;
	O.Resolution = FMath::RoundUpToPowerOfTwo(uint32(McpCharJson::Number(Payload, TEXT("resolution"), 512, 64, 4096)));
	O.Padding = int32(McpCharJson::Number(Payload, TEXT("padding"), FMath::Max(4, O.Resolution / 128), 0, 64));
	O.Front = McpCharJson::Number(Payload, TEXT("front"), 0.03 * Diagonal, 0.0, 1e5);
	O.Rear = McpCharJson::Number(Payload, TEXT("rear"), 0.03 * Diagonal, 0.0, 1e5);
	O.AoRays = int32(McpCharJson::Number(Payload, TEXT("aoRays"), 16, 0, 256));
	O.AoDistance = McpCharJson::Number(Payload, TEXT("aoDistance"), 0.1 * Diagonal, 1e-3, 1e6);
	O.CurvatureScale = McpCharJson::Number(Payload, TEXT("curvatureScale"), 0.0, 0.0, 1e6);
	const int32 Tiles = int32(McpCharJson::Number(Payload, TEXT("tiles"), 1, 1, 10));
	// slotColors: one sRGB #RRGGBB per slot of the high mesh, baked into BaseColor (painted marks become texture).
	const TArray<TSharedPtr<FJsonValue>>* Colors = nullptr;
	if (Payload->TryGetArrayField(TEXT("slotColors"), Colors) && Colors->Num())
	{
		int32 Slots = 1;
		for (const int32 Group : W->HighMesh.TriGroups) Slots = FMath::Max(Slots, Group + 1);
		for (const TSharedPtr<FJsonValue>& Value : *Colors)
		{
			FString Hex;
			bool bHex = Value.IsValid() && Value->TryGetString(Hex);
			const FString Given = Hex;
			Hex.RemoveFromStart(TEXT("#"));
			bHex = bHex && Hex.Len() == 6;
			for (const TCHAR Ch : Hex) bHex = bHex && FChar::IsHexDigit(Ch);
			if (!bHex) return Fail(FString::Printf(TEXT("slotColors[%d] '%s' is not a #RRGGBB colour"), O.SlotColors.Num(), *Given), TEXT("INVALID_ARGUMENT"));
			O.SlotColors.Add(FLinearColor::FromSRGBColor(FColor::FromHex(Hex)));
		}
		if (O.SlotColors.Num() < Slots)
			return Fail(FString::Printf(TEXT("slotColors gives %d colours but the high mesh uses slots 0 to %d: give one per slot"), O.SlotColors.Num(), Slots - 1), TEXT("INVALID_ARGUMENT"));
	}
	W->MinCoverage = McpCharJson::Number(Payload, TEXT("minCoverage"), 0.99, 0.0, 1.0);
	W->MaxNormalDegrees = McpCharJson::Number(Payload, TEXT("maxNormalError"), 2.0, 0.01, 90.0);
	W->Result = MakeShared<FJsonObject>();
	UStaticMesh* Baked = Low;
	// Every output checked before anything is written: a texture or static mesh there is refilled or replaced, any other
	// asset there refused, and so are the low and high meshes themselves as the repacked mesh's path.
	FString MeshPath, PathCode;
	if (!CheckTexturePaths(Folder, Base, O.SlotColors.Num() > 0, Why, PathCode)) return Fail(Why, PathCode);
	if (W->bRepacked)
	{
		const FString DefaultMesh = FString::Printf(TEXT("SM_%s_Low"), *Base);
		const TSharedPtr<FJsonObject> MeshPayload = MakeShared<FJsonObject>();
		MeshPayload->SetStringField(TEXT("outputPath"), McpCharJson::String(Payload, TEXT("outputMeshPath"), *(Folder / DefaultMesh)));
		if (!McpCharJson::OutputPath(MeshPayload, TEXT("/Game/Baked/"), *DefaultMesh, MeshPath, Why)) return Fail(Why, TEXT("INVALID_PATH"));
		const TArray<FString> Sources = {Low->GetOutermost()->GetName(), HighAsset->GetOutermost()->GetName()};
		if (McpCharWork::ReadsFrom(MeshPath, Sources, Why, PathCode)) return Fail(Why, PathCode);
		const FString Map = TextureAt(Folder, Base, O.SlotColors.Num() > 0, MeshPath);
		if (!Map.IsEmpty()) return Fail(FString::Printf(TEXT("outputMeshPath %s is where this bake writes its %s map; give the repacked mesh another path. Nothing was written."), *MeshPath, *Map), TEXT("INVALID_ARGUMENT"));
		UObject* Existing = nullptr;
		if (!McpCheckOwnOutputPath(MeshPath, UStaticMesh::StaticClass(), Low, Existing, Why, PathCode)) return Fail(Why, PathCode);
		// The repack's input, the low mesh as read with its corner copies and charts, is taken before it is read; the
		// memory the bake holds (with the worker's low-mesh workspace) is checked against the tiles the packing plan
		// uses, and taken, before it writes anything.
		const int64 RepackHeld = McpCharWork::MeshReadBytes(Low) + RepackTriangleBytes * McpCharWork::MeshReadTriangles(Low);
		if (!Need(InputsHeld + RepackHeld)) return Fail(Why, Code);
		Baked = Repack(Low, Tiles, O.Resolution, O.Padding, MeshPath, [&](int32 TilesUsed, FString& OutCode, FString& OutWhy)
		{
			OutWhy = BakeOverBudget(O, TilesUsed);
			if (!OutWhy.IsEmpty())
			{
				OutCode = TEXT("BUDGET_EXCEEDED");
				return false;
			}
			// The repacked mesh has the triangles of the read (at most three vertices each).
			const int64 Tris = McpCharWork::MeshReadTriangles(Low);
			return McpCharWork::Need(W->Hold, InputsHeld + RepackHeld + BakeBytes(O.Resolution, TilesUsed, O.SlotColors.Num() > 0, O.CurvatureScale > 0.0) + LowWorkBytes(Tris, 3 * Tris),
				TEXT("This bake"), OutWhy, OutCode);
		}, W->Result, Code, Why);
		if (!Baked) return Fail(Why, Code);
	}
	if (!ReadLow(Baked, W->Low, Why)) return Fail(Why, TEXT("READ_FAILED"));
	// The tiles the UVs reach, along one row of UDIMs (1001 + u).
	int32 Used = 1;
	for (const FVector2d& Uv : W->Low.Uvs)
	{
		if (Uv.Y < -1e-6 || Uv.Y > 1.0 + 1e-6 || Uv.X < -1e-6 || Uv.X > 10.0)
			return Fail(FString::Printf(TEXT("The low mesh's UV (%.3f, %.3f) lies off the first row of UDIM tiles (u 0 to 10, v 0 to 1): bake with repack true."), Uv.X, Uv.Y), TEXT("UV_OUTSIDE_TILES"));
		Used = FMath::Max(Used, FMath::Min(10, FMath::FloorToInt32(Uv.X - 1e-9) + 1));
	}
	const FString Over = BakeOverBudget(O, Used);
	if (!Over.IsEmpty()) return Fail(Over, TEXT("BUDGET_EXCEEDED"));
	if (!Need(InputsHeld + BakeBytes(O.Resolution, Used, O.SlotColors.Num() > 0, O.CurvatureScale > 0.0) + LowWorkBytes(W->Low.NumTriangles(), W->Low.Positions.Num()))) return Fail(Why, Code);
	W->Tiles = Used;
	W->LowPath = Baked->GetPathName();
	W->LowName = Baked->GetName();
	W->HighName = HighAsset->GetName();
	W->HighPath = HighAsset->GetPathName();
	W->HighReadBytes = McpCharWork::MeshReadBytes(HighAsset);
	W->LowAsset = Baked;
	W->HighAsset = HighAsset;
	const McpCharWork::FRun Run = McpCharWork::Begin(Self, RequestId, TEXT("manage_geometry bake_mesh_maps"));
	if (!McpCharWork::Then(Run, [W, Run]() { W->bDone = RunBake(*W, Run); }, [W, Run, Socket](UEngineWireSubsystem& Owner) { AnswerBake(Owner, W, Run, Socket); }))
	{
		const FString Kept = W->bRepacked ? FString::Printf(TEXT(" The repacked low mesh %s was written and saved, and stays."), *W->LowPath) : FString();
		McpCharWork::Refused(Self, Run, Socket, FString::Printf(TEXT("The bake did not start: %s. No texture was written.%s"), McpCharWork::NoWorker(), *Kept), TEXT("WORKER_UNAVAILABLE"),
			TEXT("the bake was stopped before it started and no texture was written.") + Kept);
	}
	return true;
}
#else
bool HandleBakeMeshMaps(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Self.SendAutomationError(Socket, RequestId, TEXT("bake_mesh_maps needs Geometry Script, which this engine lacks"), TEXT("GEOMETRY_SCRIPT_UNAVAILABLE"));
	return true;
}
#endif
} // namespace McpBake
