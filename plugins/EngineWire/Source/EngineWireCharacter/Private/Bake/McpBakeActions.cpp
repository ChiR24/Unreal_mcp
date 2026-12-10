// Copyright (c) 2025 EngineWire Contributors

#include "Bake/McpBakeProof.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "EngineWireSubsystem.h"
#include "McpCharJson.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "EditorAssetLibrary.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "HAL/PlatformTime.h"
#include "Misc/PackageName.h"
#endif

namespace McpBake
{
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
bool HandleBakeMeshMaps(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const double Start = FPlatformTime::Seconds();
	FString Why, Code;
	auto Fail = [&](const FString& Message, const TCHAR* ErrorCode)
	{
		Self.SendAutomationError(Socket, RequestId, Message, ErrorCode);
		return true;
	};
	auto Load = [&](const TCHAR* Field) { return Cast<UStaticMesh>(UEditorAssetLibrary::LoadAsset(McpCharJson::String(Payload, Field, TEXT("")))); };
	UStaticMesh* Low = Load(TEXT("lowMeshPath"));
	UStaticMesh* HighAsset = Load(TEXT("highMeshPath"));
	if (!Low || !HighAsset) return Fail(FString::Printf(TEXT("No static mesh at %s '%s'."), Low ? TEXT("highMeshPath") : TEXT("lowMeshPath"), *McpCharJson::String(Payload, Low ? TEXT("highMeshPath") : TEXT("lowMeshPath"), TEXT(""))), TEXT("ASSET_NOT_FOUND"));
	FString Folder = McpCharJson::String(Payload, TEXT("outputPath"), TEXT("/Game/Baked"));
	Folder.RemoveFromEnd(TEXT("/"));
	if (!Folder.StartsWith(TEXT("/Game/")) || !FPackageName::IsValidLongPackageName(Folder))
		return Fail(FString::Printf(TEXT("outputPath %s is not a folder under /Game: baked maps are written to the project"), *Folder), TEXT("INVALID_PATH"));
	const FString Base = McpCharJson::String(Payload, TEXT("name"), *Low->GetName().Replace(TEXT("SM_"), TEXT("")));
	if (Base.IsEmpty() || Base.Len() > 64 || Base.Contains(TEXT("/")) || Base.Contains(TEXT(".")) || Base.Contains(TEXT(" "))) return Fail(FString::Printf(TEXT("name '%s' is not a plain asset name"), *Base), TEXT("INVALID_ARGUMENT"));
	McpSpatial::FMesh HighMesh;
	if (!McpSpatialMeshes::ReadStaticMesh(HighAsset, FTransform::Identity, HighMesh, Why)) return Fail(Why, TEXT("READ_FAILED"));
	const FHigh High(HighMesh);
	const double Diagonal = High.Bounds.GetSize().Size();
	FOptions O;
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
		for (const int32 Group : High.Groups) Slots = FMath::Max(Slots, Group + 1);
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
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	UStaticMesh* Baked = Low;
	const bool bRepack = McpCharJson::Flag(Payload, TEXT("repack"), true);
	// Every output checked before anything is written: a texture or static mesh there is refilled or replaced, any other
	// asset there refused, and so is the low mesh itself as the repacked mesh's path.
	FString MeshPath, PathCode;
	if (!CheckTexturePaths(Folder, Base, O.SlotColors.Num() > 0, Why, PathCode)) return Fail(Why, *PathCode);
	if (bRepack)
	{
		const FString DefaultMesh = FString::Printf(TEXT("SM_%s_Low"), *Base);
		const TSharedPtr<FJsonObject> MeshPayload = MakeShared<FJsonObject>();
		MeshPayload->SetStringField(TEXT("outputPath"), McpCharJson::String(Payload, TEXT("outputMeshPath"), *(Folder / DefaultMesh)));
		if (!McpCharJson::OutputPath(MeshPayload, TEXT("/Game/Baked/"), *DefaultMesh, MeshPath, Why)) return Fail(Why, TEXT("INVALID_PATH"));
		UObject* Existing = nullptr;
		if (!McpCheckOwnOutputPath(MeshPath, UStaticMesh::StaticClass(), Low, Existing, Why, PathCode)) return Fail(Why, *PathCode);
		Baked = Repack(Low, Tiles, O.Resolution, O.Padding, MeshPath, Result, Code, Why);
		if (!Baked) return Fail(Why, *Code);
	}
	FLow Render;
	if (!ReadLow(Baked, Render, Why)) return Fail(Why, TEXT("READ_FAILED"));
	// The tiles the UVs reach, along one row of UDIMs (1001 + u).
	int32 Used = 1;
	for (const FVector2d& Uv : Render.Uvs)
	{
		if (Uv.Y < -1e-6 || Uv.Y > 1.0 + 1e-6 || Uv.X < -1e-6 || Uv.X > 10.0)
			return Fail(FString::Printf(TEXT("The low mesh's UV (%.3f, %.3f) lies off the first row of UDIM tiles (u 0 to 10, v 0 to 1): bake with repack true."), Uv.X, Uv.Y), TEXT("UV_OUTSIDE_TILES"));
		Used = FMath::Max(Used, FMath::Min(10, FMath::FloorToInt32(Uv.X - 1e-9) + 1));
	}
	TArray<FTileMaps> Maps = BakeTiles(Render, High, O, Used);
	const double CurvatureScale = O.CurvatureScale > 0.0 ? O.CurvatureScale : CurvatureRange(Maps);
	const double HeightRange = FMath::Max3(O.Front, O.Rear, 1e-6);
	TArray<UTexture2D*> Textures;
	TArray<TArray<FBakeImage>> Stored;
	if (!WriteTextures(Maps, Folder, Base, HeightRange, CurvatureScale, Textures, Stored, Why)) return Fail(Why, TEXT("WRITE_FAILED"));
	int32 Failed = 0;
	const TSharedPtr<FJsonObject> Rules = Prove(Render, Maps, Stored, bRepack, HeightRange, McpCharJson::Number(Payload, TEXT("minCoverage"), 0.99, 0.0, 1.0),
		McpCharJson::Number(Payload, TEXT("maxNormalError"), 2.0, 0.01, 90.0), Result, Failed);
	TArray<TSharedPtr<FJsonValue>> Changed, Names;
	TSharedPtr<FJsonObject> ByMap = MakeShared<FJsonObject>();
	for (UTexture2D* T : Textures)
	{
		Changed.Add(MakeShared<FJsonValueString>(T->GetPathName()));
		ByMap->SetStringField(T->GetName().RightChop(Base.Len() + 3), T->GetPathName());
	}
	if (Baked != Low) Changed.Add(MakeShared<FJsonValueString>(Baked->GetPathName()));
	Result->SetStringField(TEXT("verdict"), Failed == 0 ? TEXT("pass") : TEXT("fail"));
	Result->SetNumberField(TEXT("failed"), Failed);
	Result->SetObjectField(TEXT("rules"), Rules);
	Result->SetObjectField(TEXT("textures"), ByMap);
	Result->SetNumberField(TEXT("tiles"), Used);
	Result->SetNumberField(TEXT("resolution"), O.Resolution);
	Result->SetNumberField(TEXT("heightRange"), HeightRange);
	Result->SetNumberField(TEXT("curvatureScale"), CurvatureScale);
	Result->SetNumberField(TEXT("front"), O.Front);
	Result->SetNumberField(TEXT("rear"), O.Rear);
	Result->SetNumberField(TEXT("highTriangles"), High.Indices.Num() / 3);
	Result->SetNumberField(TEXT("lowTriangles"), Render.NumTriangles());
	Result->SetStringField(TEXT("lowMeshPath"), Baked->GetPathName());
	Result->SetArrayField(TEXT("changedAssets"), Changed);
	Result->SetNumberField(TEXT("seconds"), FPlatformTime::Seconds() - Start);
	const FString Verdict = Failed == 0 ? FString(TEXT("every rule held")) : FString::Printf(TEXT("%d check%s did not hold"), Failed, Failed == 1 ? TEXT("") : TEXT("s"));
	Self.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Baked %d maps of %s onto %s over %d UDIM tile(s) at %d, %s."), Textures.Num(), *HighAsset->GetName(), *Baked->GetName(), Used,
		O.Resolution, *Verdict), Result);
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
