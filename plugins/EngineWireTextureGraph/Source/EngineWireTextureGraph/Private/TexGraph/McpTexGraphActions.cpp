// Copyright (c) 2025 EngineWire Contributors

#include "TexGraph/McpTexGraphActions.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EngineWireSubsystem.h"
#include "Engine/Texture2D.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "HAL/PlatformTime.h"
#include "Misc/PackageName.h"
#include "TexGraph/McpTexGraphEngine.h"

#if MCP_HAS_TEXTURE_GRAPH
#include "Safety/McpSafeOperationsAssetSave.h"
#include "TextureGraph.h"
#include "TextureGraphEngine.h"
#endif

namespace McpTexGraph
{
namespace
{
/** A /Game path from Field, Default when it is absent; a trailing / takes DefaultName. A folder may be /Game itself.
 *  Past the 1023 characters an engine name holds, a path is refused before any name is made from it. */
bool GamePath(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, const FString& Default, const FString& DefaultName, bool bFolder, FString& Out, FString& Why)
{
	FString Path;
	if (!Payload->TryGetStringField(Field, Path) || Path.IsEmpty()) Path = Default;
	if (Path.EndsWith(TEXT("/")) && !DefaultName.IsEmpty()) Path += DefaultName;
	Path.RemoveFromEnd(TEXT("/"));
	if (Path.Contains(TEXT("."))) Path = Path.Left(Path.Find(TEXT(".")));
	if (Path.Len() >= NAME_SIZE)
	{
		Why = FString::Printf(TEXT("%s is %d characters, past the 1023 a package name holds"), Field, Path.Len());
		return false;
	}
	const bool bGameRoot = bFolder && Path == TEXT("/Game");
	if (!bGameRoot && (!Path.StartsWith(TEXT("/Game/")) || !FPackageName::IsValidLongPackageName(Path)))
	{
		Why = FString::Printf(TEXT("%s %s is no package path under /Game: generated assets are written to the project, never to engine or plugin content"), Field, *Path.Left(256));
		return false;
	}
	Out = Path;
	return true;
}

TArray<TSharedPtr<FJsonValue>> Strings(const TArray<FString>& In)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const FString& S : In) Out.Add(MakeShared<FJsonValueString>(S));
	return Out;
}
} // namespace

bool HandleCompileTextureGraph(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const double Start = FPlatformTime::Seconds();
	FString Code, Why, AssetPath, ExportFolder;
	auto Fail = [&](const FString& Message, const FString& ErrorCode)
	{
		Self.SendAutomationError(Socket, RequestId, Message, ErrorCode);
		return true;
	};
	TArray<FNodeSpec> Nodes;
	if (!Parse(Payload, Nodes, Code, Why)) return Fail(Why, Code);
	FCompiled Compiled;
	if (!Compile(Nodes, Compiled, Code, Why)) return Fail(Why, Code);
	if (!GamePath(Payload, TEXT("outputPath"), TEXT("/Game/TextureGraphs/"), TEXT("TG_Graph"), false, AssetPath, Why)) return Fail(Why, TEXT("INVALID_PATH"));
	bool bExport = false;
	Payload->TryGetBoolField(TEXT("export"), bExport);
	// The export folder is checked where it is used: given, or exported to. Otherwise it is the graph's own folder, a
	// /Game folder by construction, only recorded on the outputs.
	FString GivenFolder;
	const FString GraphFolder = FPackageName::GetLongPackagePath(AssetPath);
	ExportFolder = GraphFolder;
	const bool bFolderGiven = Payload->TryGetStringField(TEXT("exportFolder"), GivenFolder) && !GivenFolder.IsEmpty();
	if ((bFolderGiven || bExport) && !GamePath(Payload, TEXT("exportFolder"), GraphFolder, FString(), true, ExportFolder, Why)) return Fail(Why, TEXT("INVALID_PATH"));
#if MCP_HAS_TEXTURE_GRAPH
	// The caller's paths and what the graph's path holds, before anything is loaded or written there: a texture graph is
	// replaced, any other asset refused.
	UObject* Existing = nullptr;
	if (!McpCheckOwnOutputPath(AssetPath, UTextureGraph::StaticClass(), nullptr, Existing, Why, Code)) return Fail(Why, Code);
	// Refused before anything is written: an export asked for that this editor cannot render.
	if (bExport && !TextureGraphEngine::GetBlobber())
		return Fail(TEXT("export: the Texture Graph engine is not running in this editor (it needs a rendering device; an editor started with -nullrhi has none). Nothing was written; call again without export to write the graph only."),
			TEXT("EXPORT_UNAVAILABLE"));
	// The engine asserts (and the editor dies) when a graph is made without the plugin's own materials, as in an engine
	// installed without plugin content; refused here with the reason instead.
	if (!FPackageName::DoesPackageExist(TEXT("/TextureGraph/Materials/Scene/M_BasicMaterial")))
		return Fail(TEXT("The TextureGraph plugin's content (/TextureGraph/Materials) is missing from this engine install, and the Texture Graph engine cannot make a graph without it. Reinstall the engine with plugin content."),
			TEXT("TEXTURE_GRAPH_CONTENT_MISSING"));
	// The engine's export writes T_<graph>_<output> textures in the export folder: a texture there is written again, any
	// other asset there refused before the graph is built.
	for (const FNodeSpec& Spec : Compiled.Order)
	{
		if (!bExport || !Spec.IsOutput()) continue;
		UObject* Held = nullptr;
		const FString Texture = ExportFolder / FString::Printf(TEXT("T_%s_%s"), *FPackageName::GetShortName(AssetPath), *Spec.OutputName);
		if (!McpCheckOwnOutputPath(Texture, UTexture2D::StaticClass(), nullptr, Held, Why, Code)) return Fail(Why, Code);
	}
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	FBuilt Built;
	if (!Build(Compiled, AssetPath, Cast<UTextureGraph>(Existing), ExportFolder, Result, Built, Code, Why)) return Fail(Why, Code);
	if (!McpSafeOperations::McpSafeAssetSave(Built.Asset))
	{
		// A new graph that cannot be saved is not left in memory at the path; a replaced one stays as the edit it is, one
		// undo step, unsaved.
		if (!Built.bReplaced) Discard(Built.Asset);
		return Fail(FString::Printf(TEXT("%s was built but could not be saved; %s"), *AssetPath,
						Built.bReplaced ? TEXT("the replaced graph is changed in the editor, unsaved, as one undo step") : TEXT("the new graph was not kept")),
			TEXT("SAVE_FAILED"));
	}
	int32 Failed = 0;
	const TSharedPtr<FJsonObject> Rules = Prove(Compiled, Built, Failed, Result);
	TArray<FString> Changed = {Built.Asset->GetPathName()};
	if (bExport)
	{
		if (!Export(Built, Compiled, ExportFolder, Result, Failed, Code, Why)) return Fail(Why, Code);
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (Result->TryGetArrayField(TEXT("exports"), Rows))
			for (const TSharedPtr<FJsonValue>& Row : *Rows)
			{
				FString Path;
				if (Row->AsObject()->TryGetStringField(TEXT("path"), Path)) Changed.Add(Path);
			}
		Rules->SetObjectField(TEXT("exports"), [&]
		{
			TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
			const int32 Outputs = Compiled.Order.FilterByPredicate([](const FNodeSpec& S) { return S.IsOutput(); }).Num();
			R->SetNumberField(TEXT("checked"), Outputs);
			const int32 NotAsSet = int32(Result->GetNumberField(TEXT("exportsNotAsSet")));
			R->SetNumberField(TEXT("failed"), Outputs - (Changed.Num() - 1) + NotAsSet);
			R->SetStringField(TEXT("text"), FString::Printf(TEXT("%d of %d outputs rendered and saved as textures, %d not at the size, colour space or format set"), Changed.Num() - 1, Outputs, NotAsSet));
			return R;
		}());
	}
	TArray<FString> Order;
	TArray<TSharedPtr<FJsonValue>> Waves;
	int32 WaveCount = 0;
	for (int32 I = 0; I < Compiled.Order.Num(); ++I)
	{
		Order.Add(Compiled.Order[I].Id);
		Waves.Add(MakeShared<FJsonValueNumber>(Compiled.Waves[I]));
		WaveCount = FMath::Max(WaveCount, Compiled.Waves[I] + 1);
	}
	TSharedPtr<FJsonObject> Merged = MakeShared<FJsonObject>();
	for (const auto& M : Compiled.Merged) Merged->SetStringField(M.Key, M.Value);
	Result->SetStringField(TEXT("assetPath"), Built.Asset->GetPathName());
	Result->SetBoolField(TEXT("replaced"), Built.bReplaced);
	Result->SetStringField(TEXT("exportFolder"), ExportFolder);
	Result->SetStringField(TEXT("verdict"), Failed == 0 ? TEXT("pass") : TEXT("fail"));
	Result->SetNumberField(TEXT("failed"), Failed);
	Result->SetObjectField(TEXT("rules"), Rules);
	Result->SetArrayField(TEXT("order"), Strings(Order));
	Result->SetArrayField(TEXT("waves"), Waves);
	Result->SetNumberField(TEXT("waveCount"), WaveCount);
	Result->SetArrayField(TEXT("dead"), Strings(Compiled.Dead));
	Result->SetObjectField(TEXT("merged"), Merged);
	Result->SetNumberField(TEXT("edgesGiven"), Compiled.Edges);
	Result->SetNumberField(TEXT("edgesBuilt"), Built.Edges.Num());
	Result->SetNumberField(TEXT("nodesGiven"), Nodes.Num());
	Result->SetNumberField(TEXT("nodesBuilt"), Compiled.Order.Num());
	Result->SetArrayField(TEXT("changedAssets"), Strings(Changed));
	Result->SetNumberField(TEXT("seconds"), FPlatformTime::Seconds() - Start);
	const FString Message = FString::Printf(TEXT("Compiled %s: %d of %d nodes built (%d dead, %d merged) in %d waves%s, %s."), *Built.Asset->GetPathName(), Compiled.Order.Num(), Nodes.Num(), Compiled.Dead.Num(),
		Compiled.Merged.Num(), WaveCount, bExport ? TEXT(", outputs exported") : TEXT(""), Failed == 0 ? TEXT("every rule held") : *FString::Printf(TEXT("%d failed"), Failed));
	Self.SendAutomationResponse(Socket, RequestId, true, Message, Result);
	return true;
#else
	return Fail(TEXT("compile_texture_graph needs this engine's Texture Graph API (UE 5.6 and later), which this build lacks."), TEXT("TEXTURE_GRAPH_UNAVAILABLE"));
#endif
}
} // namespace McpTexGraph
