// Copyright (c) 2025 EngineWire Contributors
//
// manage_asset share_material_parents (McpMaterialSharedParent.h): groups the materials given by e-matching each
// group's first material, as a pattern over its constants, against the others in one saturated e-graph; with apply,
// makes each group's parent (a copy of that material whose differing constants are parameters) and an instance of it
// per member, checks the instances compile no shader permutation of their own, and measures shader maps, shaders and
// instructions before and after on this editor's shader platform.

#include "Domains/AssetWorkflow/EGraph/Instance/McpMaterialSharedParentShare.h"

#include "Domains/AssetWorkflow/Analysis/McpAssetAnalysisShared.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphHandlers.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLive.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrHandlers.h"
#include "Materials/Material.h"

namespace McpMaterialEGraph
{
bool HandleShareParents(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	TArray<UMaterial*> Materials;
	FString Error;
	int32 NotRead = 0;
	if (!Collect(Payload, Materials, Error, NotRead))
	{
		Bridge->SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
		return true;
	}
	Materials.Sort([](const UMaterial& A, const UMaterial& B) { return A.GetPathName() < B.GetPathName(); });
	const bool bApply = GetJsonBoolField(Payload, TEXT("apply"), false);
	const bool bMeasure = GetJsonBoolField(Payload, TEXT("measure"), bApply);
	FString Destination = GetJsonStringField(Payload, TEXT("destination"));
	if (!Destination.IsEmpty())
	{
		const FString Safe = SanitizeProjectRelativePath(Destination);
		if (Safe.IsEmpty())
		{
			Bridge->SendAutomationError(Socket, RequestId, McpPathRefusalMessage(TEXT("destination"), Destination), TEXT("INVALID_ARGUMENT"));
			return true;
		}
		Destination = Safe;
	}
	const FMcpRunnerLimits Limits = LimitsFrom(Payload, 12, 200000, 20.0);
	const double Began = FPlatformTime::Seconds();

	// Every material as it is, parameter defaults out of the keys, in one saturated e-graph.
	FLowerOptions Loose;
	Loose.bParameterDefaultsInKey = false;
	FMcpEGraph Graph(&Analysis());
	TArray<FRead> Reads;
	FMcpRunReport Report;
	TArray<FString> Skipped;
	ReadAll(Materials, Loose, Limits, Graph, Reads, Report, Skipped);

	TArray<FGroup> Groups;
	TArray<FString> Unmatched;
	int64 Steps = 0;
	const bool bExplain = GetJsonBoolField(Payload, TEXT("explain"), false);
	GroupMaterials(Reads, Graph, bExplain, Groups, Unmatched, Skipped, Steps);

	FShareOptions Options;
	Options.bApply = bApply;
	Options.bMeasure = bMeasure;
	Options.bSave = GetJsonBoolField(Payload, TEXT("save"), false);
	Options.Destination = Destination;
	FShareTotals Totals;
	TArray<TSharedPtr<FJsonValue>> Rows;
	TArray<TSharedPtr<FJsonValue>> Changed;
	int32 Grouped = 0, Failed = 0;
	for (const FGroup& Group : Groups)
	{
		Grouped += Group.Members.Num();
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		ShareGroup(Group, Reads, Graph, Options, Totals, *Row, Changed);
		Failed += Row->HasField(TEXT("error")) ? 1 : 0;
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}

	TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
	Out->SetNumberField(TEXT("materialsRead"), Reads.Num());
	ReportNotRead(Out, NotRead);
	Out->SetArrayField(TEXT("skipped"), McpHandlerUtils::ToJsonStringArray(Skipped));
	Out->SetArrayField(TEXT("groups"), Rows);
	Out->SetNumberField(TEXT("materialsGrouped"), Grouped);
	Out->SetNumberField(TEXT("shaderMapsSaved"), Grouped - Groups.Num());
	Out->SetNumberField(TEXT("matchSteps"), static_cast<double>(Steps));
	if (bExplain)
	{
		Out->SetArrayField(TEXT("unmatched"), McpHandlerUtils::ToJsonStringArray(Unmatched));
	}
	if (bApply)
	{
		Out->SetArrayField(TEXT("changedAssets"), Changed);
		Out->SetNumberField(TEXT("groupsFailed"), Failed);
		Out->SetNumberField(TEXT("shaderMapsBefore"), Totals.MapsBefore);
		Out->SetNumberField(TEXT("shaderMapsAfter"), Totals.MapsAfter);
		if (bMeasure)
		{
			Out->SetNumberField(TEXT("shadersBefore"), Totals.ShadersBefore);
			Out->SetNumberField(TEXT("shadersAfter"), Totals.ShadersAfter);
		}
	}
	TSharedPtr<FJsonObject> Saturation = MakeShared<FJsonObject>();
	Saturation->SetStringField(TEXT("stop"), Report.StopText());
	Saturation->SetNumberField(TEXT("eNodes"), Report.Nodes);
	Saturation->SetNumberField(TEXT("seconds"), Report.Seconds);
	Out->SetObjectField(TEXT("saturation"), Saturation);
	Out->SetNumberField(TEXT("seconds"), FPlatformTime::Seconds() - Began);
	Bridge->SendAutomationResponse(Socket, RequestId, !bApply || Failed == 0,
		FString::Printf(TEXT("%d material(s): %d group(s) of %d material(s) can share a parent (%d shader map(s) fewer)%s."), Reads.Num(), Groups.Num(), Grouped,
			Grouped - Groups.Num(), !bApply ? TEXT(" (dry run: pass apply true to make the parents and instances)")
				: Failed == 0 ? TEXT(", parents and instances made")
				: *FString::Printf(TEXT("; parents and instances made for %d, and %d failed (each group's error says why; check each group for partial outputs)"), Groups.Num() - Failed, Failed)),
		Out, bApply && Failed > 0 ? TEXT("PARTIAL_FAILURE") : TEXT(""));
	return true;
}
} // namespace McpMaterialEGraph
