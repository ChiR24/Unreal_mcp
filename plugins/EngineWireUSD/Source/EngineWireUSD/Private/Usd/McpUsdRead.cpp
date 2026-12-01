// Copyright (c) 2025 EngineWire Contributors
//
// Opening a stage for verify_usd (McpUsdPxr.h), its composition, units and OpenUSD's validators.

#include "Usd/McpUsdPxr.h"

#if MCP_HAS_USD // OpenUSD is linked (EngineWireUSD.Build.cs)

#include "USDIncludesStart.h"
#include "pxr/base/tf/errorMark.h"
#include "pxr/usd/pcp/errors.h"
#if !MCP_HAS_USD_STAGE_COMPOSITION_ERRORS
#include "pxr/usd/pcp/layerStack.h"
#include "pxr/usd/pcp/primIndex.h"
#include "pxr/usd/usd/primRange.h"
#include "pxr/usd/usd/schemaRegistry.h"
#endif
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/usdGeom/metrics.h"
#include "pxr/usd/usdGeom/tokens.h"
#include "pxr/usd/usdUtils/dependencies.h"
#if MCP_HAS_USD_VALIDATION
#include "pxr/usd/sdr/registry.h"
#include "pxr/usdValidation/usdValidation/context.h"
#include "pxr/usdValidation/usdValidation/error.h"
#include "pxr/usdValidation/usdValidation/registry.h"
#endif
#include "USDIncludesEnd.h"

namespace McpUsd
{
namespace
{
TArray<FString> Drain(pxr::TfErrorMark& Mark)
{
	TArray<FString> Out;
	for (auto It = Mark.GetBegin(); It != Mark.GetEnd(); ++It)
	{
		Out.Add(FString::Printf(TEXT("%s (%s)"), *ToFString(It->GetCommentary()), *ToFString(It->GetSourceFunction())));
	}
	Mark.Clear();
	return Out;
}
} // namespace

void CheckComposition(const pxr::UsdStageRefPtr& Stage, FMcpUsdReport& Out)
{
	TArray<FString> Errors;
#if MCP_HAS_USD_STAGE_COMPOSITION_ERRORS
	for (const pxr::PcpErrorBasePtr& Each : Stage->GetCompositionErrors())
	{
		Errors.Add(ToFString(Each->ToString()));
	}
#else
	// An older OpenUSD (UE 5.5) has no list of them on the stage: the root layer stack holds the sublayer errors and each prim
	// index the errors of its own arcs.
	const pxr::PcpPrimIndex& RootIndex = Stage->GetPseudoRoot().GetPrimIndex();
	if (RootIndex.IsValid() && RootIndex.GetRootNode().GetLayerStack())
	{
		for (const pxr::PcpErrorBasePtr& Each : RootIndex.GetRootNode().GetLayerStack()->GetLocalErrors())
		{
			Errors.AddUnique(ToFString(Each->ToString()));
		}
	}
	for (const pxr::UsdPrim& Prim : pxr::UsdPrimRange::AllPrims(Stage->GetPseudoRoot()))
	{
		for (const pxr::PcpErrorBasePtr& Each : Prim.GetPrimIndex().GetLocalErrors())
		{
			Errors.AddUnique(ToFString(Each->ToString()));
		}
	}
#endif
	Out.Add(true, TEXT("composition"), TEXT("Composition errors: a sublayer, reference or payload that does not resolve or does not hold the prim it names, a cycle, or an invalid arc."), Errors);
	std::vector<pxr::SdfLayerRefPtr> Layers;
	std::vector<std::string> Assets, Unresolved;
	const std::string Root = Stage->GetRootLayer()->GetRealPath();
	if (!Root.empty())
	{
		pxr::TfErrorMark Mark;
		pxr::UsdUtilsComputeAllDependencies(pxr::SdfAssetPath(Root), &Layers, &Assets, &Unresolved);
		Mark.Clear();
	}
	TArray<FString> Missing;
	for (const std::string& Each : Unresolved)
	{
		Missing.Add(ToFString(Each));
	}
	Out.Add(true, TEXT("unresolved"), TEXT("Files the stage names (layers, references, payloads, textures) that resolve to nothing."), Missing);
	// The layers the stage composes from files: the session layer and other anonymous layers hold no file.
	int32 FileLayers = 0;
	for (const pxr::SdfLayerHandle& Each : Stage->GetUsedLayers())
	{
		FileLayers += Each && !Each->IsAnonymous() ? 1 : 0;
	}
	Out.Number(TEXT("layers"), FileLayers);
	Out.Number(TEXT("assets"), static_cast<double>(Assets.size()));

	const bool bUnits = pxr::UsdGeomStageHasAuthoredMetersPerUnit(Stage);
	const bool bUp = Stage->HasAuthoredMetadata(pxr::UsdGeomTokens->upAxis);
	Out.Number(TEXT("metersPerUnit"), pxr::UsdGeomGetStageMetersPerUnit(Stage));
	Out.String(TEXT("upAxis"), ToFString(pxr::UsdGeomGetStageUpAxis(Stage).GetString()));
	Out.Add(false, TEXT("units_unset"), TEXT("The stage does not declare metersPerUnit, so it is read as centimetres (0.01); a file exported in metres comes in 100 times too small."), {ToFString(Root)}, bUnits ? 0 : 1);
	Out.Add(false, TEXT("up_axis_unset"), TEXT("The stage does not declare upAxis, so it is read as the site default (Y): a Z-up export comes in lying on its back."), {ToFString(Root)}, bUp ? 0 : 1);
}

void CheckValidators(const pxr::UsdStageRefPtr& Stage, FMcpUsdReport& Out)
{
#if MCP_HAS_USD_VALIDATION
	// The shader validators look shaders up in OpenUSD's shader registry; where the engine's OpenUSD could not load the
	// registry's plugins, it knows no shader at all, so they would call every shader unknown. They are skipped and said so.
	pxr::TfErrorMark RegistryMark;
	const bool bShaders = pxr::SdrRegistry::GetInstance().GetShaderNodeByIdentifier(pxr::TfToken("UsdPreviewSurface")) != nullptr;
	TArray<FString> Skipped = Drain(RegistryMark);
	std::vector<const pxr::UsdValidationValidator*> All;
	for (const pxr::UsdValidationValidator* Each : pxr::UsdValidationRegistry::GetInstance().GetOrLoadAllValidators())
	{
		const std::string& Name = Each->GetMetadata().name.GetString();
		if (!bShaders && Name.find("ShaderSdrCompliance") != std::string::npos)
		{
			Skipped.Insert(ToFString(Name), 0);
			continue;
		}
		// Validators of what CheckComposition checks itself (composition, unresolved, units_unset, up_axis_unset), with what
		// it means for the engine, are not run twice.
		if (Name.find("CompositionErrorTest") != std::string::npos || Name.find("MissingReferenceValidator") != std::string::npos || Name.find("StageMetadataChecker") != std::string::npos)
		{
			continue;
		}
		All.push_back(Each);
	}
	Out.Add(false, TEXT("shader_registry_unavailable"), TEXT("This engine's OpenUSD shader registry knows no shader (not even UsdPreviewSurface: its shader plugins did not load), so the validators that look shaders up in it were skipped (at: those validators, then what OpenUSD raised)."), Skipped, bShaders ? 0 : 1);
	pxr::TfErrorMark Mark;
	const pxr::UsdValidationErrorVector Errors = pxr::UsdValidationContext(All).Validate(Stage);
	Out.Add(false, TEXT("validator_errors"), TEXT("Errors OpenUSD raised inside its validators (not findings about the stage): a validator's plugin that failed."), Drain(Mark));
	// One row per kind of error (validator and error name), with the first message and where it was raised.
	TMap<FString, TPair<FString, TArray<FString>>> Kinds[2];
	TMap<FString, int32> Counts[2];
	for (const pxr::UsdValidationError& Each : Errors)
	{
		if (Each.HasNoError())
		{
			continue;
		}
		const int32 Severity = Each.GetType() == pxr::UsdValidationErrorType::Error ? 0 : 1;
		const FString Kind = ToFString(Each.GetIdentifier().GetString());
		TPair<FString, TArray<FString>>& Row = Kinds[Severity].FindOrAdd(Kind);
		Row.Key = Row.Key.IsEmpty() ? ToFString(Each.GetMessage()) : Row.Key;
		++Counts[Severity].FindOrAdd(Kind);
		for (const pxr::UsdValidationErrorSite& Site : Each.GetSites())
		{
			Row.Value.AddUnique(Site.IsPrim() ? ToFString(Site.GetPrim().GetPath().GetString()) : Site.IsProperty() ? ToFString(Site.GetProperty().GetPath().GetString())
				: Site.GetLayer() ? ToFString(Site.GetLayer()->GetIdentifier()) : FString());
		}
	}
	for (int32 Severity = 0; Severity < 2; ++Severity)
	{
		for (const TPair<FString, TPair<FString, TArray<FString>>>& Each : Kinds[Severity])
		{
			Out.Add(Severity == 0, TEXT("usd_validation"), FString::Printf(TEXT("%s: %s"), *Each.Key, *Each.Value.Key), Each.Value.Value, Counts[Severity][Each.Key]);
		}
	}
	Out.Number(TEXT("validatorsRun"), static_cast<double>(All.size()));
#else
	Out.Number(TEXT("validatorsRun"), 0);
	Out.Add(false, TEXT("validators_unavailable"), TEXT("This engine's OpenUSD has no validation framework (OpenUSD 25.02 and later), so only EngineWire's own checks ran."), {}, 1);
#endif
}

void VerifyOpened(const pxr::UsdStageRefPtr& Stage, const TArray<FString>& OpenErrors, FMcpUsdReport& Out)
{
	pxr::TfErrorMark Mark;
	Out.String(TEXT("rootLayer"), ToFString(Stage->GetRootLayer()->GetIdentifier()));
	Out.Add(true, TEXT("layer_errors"), TEXT("Errors OpenUSD raised opening the stage: a layer that does not parse, or a file format it cannot read."), OpenErrors);
	CheckComposition(Stage, Out);
	CheckValidators(Stage, Out);
	CheckMeshes(Stage, Out);
	Out.Add(true, TEXT("errors_while_checking"), TEXT("Errors OpenUSD raised while the stage was read: a value of the wrong type, or a layer that failed late."), Drain(Mark));
}

bool VerifyStage(const FString& File, FMcpUsdReport& Out, FString& Error)
{
	// OpenUSD builds its schema registry once per process, from every schema plugin the engine's OpenUSD knows, the first
	// time a stage needs it. What that raises is about those plugins, not this stage (on Linux 5.5 a Windows-only engine
	// plugin declares a schema whose library is absent), so it is built first and said apart from the stage's errors.
	pxr::TfErrorMark RegistryMark;
	pxr::UsdSchemaRegistry::GetInstance();
	Out.Add(false, TEXT("schema_registry_errors"), TEXT("Errors OpenUSD raised building its schema registry from this engine's schema plugins (not about the stage): a schema declared by a plugin whose library did not load."), Drain(RegistryMark));
	pxr::TfErrorMark Mark;
	const pxr::UsdStageRefPtr Stage = pxr::UsdStage::Open(ToStd(File), pxr::UsdStage::LoadAll);
	const TArray<FString> Errors = Drain(Mark);
	if (!Stage)
	{
		Error = FString::Printf(TEXT("OpenUSD cannot open '%s'%s%s"), *File, Errors.IsEmpty() ? TEXT(".") : TEXT(": "), *FString::Join(Errors, TEXT("; ")));
		return false;
	}
	VerifyOpened(Stage, Errors, Out);
	return true;
}

} // namespace McpUsd

#endif // MCP_HAS_USD
