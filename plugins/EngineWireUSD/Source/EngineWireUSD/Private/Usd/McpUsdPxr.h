// Copyright (c) 2025 EngineWire Contributors
//
// The OpenUSD reader and USD Stage driver behind IMcpUsdBridge (EngineWire/Public/McpUsdBridge.h). verify_usd reads a
// USD file, or the stage a USD Stage actor shows, and says whether it holds up: every layer, reference, payload and asset
// resolves, composition raised no error, the units and up axis are declared, OpenUSD's own validators pass, and each
// mesh has sound topology and geometry (check_mesh's reading of what the engine would import), with UVs, a bound material
// and a true extent. On a live stage it also says whether the level still shows the stage: a component for each mesh,
// placed where the prim is, and each layer in step with its file (unsaved_edits, stale, conflict).

#pragma once

#if MCP_HAS_USD // OpenUSD is linked (EngineWireUSD.Build.cs)

#include "McpUsdBridge.h"

#include "USDIncludesStart.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/usd/stage.h"
#include "USDIncludesEnd.h"

class AActor;

namespace McpUsd
{
inline FString ToFString(const std::string& Value) { return FString(UTF8_TO_TCHAR(Value.c_str())); }
inline std::string ToStd(const FString& Value) { return std::string(TCHAR_TO_UTF8(*Value)); }

// The checks of an opened stage (OpenErrors: what OpenUSD raised opening it); verify_usd's file and live forms both run it.
void VerifyOpened(const pxr::UsdStageRefPtr& Stage, const TArray<FString>& OpenErrors, FMcpUsdReport& Out);
// The stage a USD Stage actor shows, null when it has none.
pxr::UsdStageRefPtr LiveStage(AActor& StageActor);
bool VerifyStage(const FString& File, FMcpUsdReport& Out, FString& Error);
void VerifyLive(AActor& StageActor, FMcpUsdReport& Out);
void RecordBaselines(AActor& StageActor);
FString RootLayerOf(AActor& StageActor);
AActor* FindStageActor(const FString& Name);

// Layers that failed to open or parse, composition errors, files nothing resolves, and the declared units and up axis.
void CheckComposition(const pxr::UsdStageRefPtr& Stage, FMcpUsdReport& Out);
// OpenUSD's own validators (every one the SDK registers), errors as problems and the rest as warnings.
void CheckValidators(const pxr::UsdStageRefPtr& Stage, FMcpUsdReport& Out);
// Each mesh: topology, then geometry as the engine would import it, UVs, material and extent.
void CheckMeshes(const pxr::UsdStageRefPtr& Stage, FMcpUsdReport& Out);

// A layer of a stage against its file: dirty (edited here and not saved), whether the file changed since the baseline
// EngineWire recorded when it opened, saved or reloaded it, and whether file and memory now differ. State: in_sync,
// unsaved_edits, stale or conflict. With no baseline (a stage opened by hand, or before an editor restart) a dirty
// layer that differs from its file is a conflict: whether the file changed too is unknown, so only an explicit push or
// pull settles it.
struct FLayerState
{
	pxr::SdfLayerRefPtr Layer;
	FString Path;
	FString State;
	uint32 DiskHash = 0;
};
TArray<FLayerState> ReadLayers(const pxr::UsdStageRefPtr& Stage);
void SetBaseline(const FLayerState& Layer);
} // namespace McpUsd

#endif // MCP_HAS_USD
