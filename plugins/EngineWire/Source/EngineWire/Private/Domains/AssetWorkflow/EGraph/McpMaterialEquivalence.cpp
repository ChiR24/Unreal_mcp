// Copyright (c) 2025 EngineWire Contributors
//
// manage_asset find_equivalent_materials: fewer shader maps and pipeline states by finding
// materials that compute the same thing. Every material given is lowered into ONE e-graph, which is saturated under
// the material rules; two materials whose every wired output lands in the same e-class compute the same values, and
// with the same shader-relevant settings they compile to the same shaders, so one can replace the other. A second pass
// leaves parameter defaults out of the keys: materials equal up to their parameter defaults are one parent with
// material instances. Within each material, a static switch whose two branches landed in one class selects nothing,
// yet every distinct value of it in a material instance is one more shader permutation to compile and precache.

#include "Domains/AssetWorkflow/EGraph/McpMaterialEquivalence.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Domains/AssetWorkflow/Analysis/McpAssetAnalysisShared.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphHandlers.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLive.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphOps.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrHandlers.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMaterial.h"
#include "Materials/Material.h"

namespace McpMaterialEGraph
{
bool HandleFindEquivalent(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	TArray<UMaterial*> Materials;
	FString Error;
	int32 NotRead = 0;
	if (!Collect(Payload, Materials, Error, NotRead))
	{
		Bridge->SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
		return true;
	}
	const FMcpRunnerLimits Limits = LimitsFrom(Payload, 12, 200000, 20.0);

	// Tier 1: everything in the keys. Tier 2: parameter defaults left out.
	FMcpEGraph Exact(&Analysis());
	// The rules that prove a static switch redundant are reported, with what each match relied on.
	Exact.SetExplanations(true);
	TArray<FRead> ExactReads;
	FMcpRunReport ExactReport;
	TArray<FString> Skipped;
	ReadAll(Materials, FLowerOptions(), Limits, Exact, ExactReads, ExactReport, Skipped);
	FLowerOptions Loose;
	Loose.bParameterDefaultsInKey = false;
	FMcpEGraph Structural(&Analysis());
	TArray<FRead> StructuralReads;
	FMcpRunReport StructuralReport;
	TArray<FString> SkippedAgain;
	ReadAll(Materials, Loose, Limits, Structural, StructuralReads, StructuralReport, SkippedAgain);

	int32 ExactSaved = 0, StructuralSaved = 0;
	TArray<TSharedPtr<FJsonValue>> ExactGroups = Groups(Exact, ExactReads, ExactSaved);
	TArray<TSharedPtr<FJsonValue>> StructuralGroups = Groups(Structural, StructuralReads, StructuralSaved);
	// A structural group that is also an exact group says nothing new.
	TSet<FString> ExactSets;
	for (const TSharedPtr<FJsonValue>& Group : ExactGroups)
	{
		TArray<FString> Paths;
		Group->AsObject()->TryGetStringArrayField(TEXT("materials"), Paths);
		ExactSets.Add(FString::Join(Paths, TEXT(",")));
	}
	TArray<TSharedPtr<FJsonValue>> ParentGroups;
	for (const TSharedPtr<FJsonValue>& Group : StructuralGroups)
	{
		TArray<FString> Paths;
		Group->AsObject()->TryGetStringArrayField(TEXT("materials"), Paths);
		if (!ExactSets.Contains(FString::Join(Paths, TEXT(","))))
		{
			ParentGroups.Add(Group);
		}
	}

	// Static switches whose two branches are one value, per material.
	TArray<TSharedPtr<FJsonValue>> Switches;
	int32 SwitchCount = 0;
	for (const FRead& Read : ExactReads)
	{
		for (const TPair<FMcpEClassId, McpIrEGraph::FOrigin>& Item : Read.Lowering.Origins)
		{
			if (Item.Value.Op != McpMaterialEGraph::SSwitch)
			{
				continue;
			}
			++SwitchCount;
			for (const FMcpENode& Node : Exact.Class(Item.Key).Nodes)
			{
				if (Node.Op == McpMaterialEGraph::SSwitch && Node.Children.Num() == 3 && Exact.Equivalent(Node.Children[1], Node.Children[2]))
				{
					TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
					Row->SetStringField(TEXT("material"), Read.Material->GetPathName());
					Row->SetStringField(TEXT("expression"), Item.Value.Node);
					FString Name;
					for (const FMcpENode& Leaf : Exact.Class(Node.Children[0]).Nodes)
					{
						if (Leaf.IsSym())
						{
							Name = Leaf.Atom.ToString();
							Name.LeftInline(Name.Find(TEXT("|"), ESearchCase::CaseSensitive, ESearchDir::FromEnd)); // the default's mark
						}
					}
					Row->SetStringField(TEXT("parameter"), Name);
					TArray<FName> Why = Exact.Explain(Node.Children[1], Node.Children[2]);
					TArray<FString> Rules;
					for (const FName& Step : Why)
					{
						Rules.Add(Step.ToString());
					}
					Row->SetArrayField(TEXT("because"), McpHandlerUtils::ToJsonStringArray(Rules));
					Switches.Add(MakeShared<FJsonValueObject>(Row));
					break;
				}
			}
		}
	}

	TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
	Out->SetNumberField(TEXT("materialsRead"), ExactReads.Num());
	ReportNotRead(Out, NotRead);
	Out->SetArrayField(TEXT("skipped"), McpHandlerUtils::ToJsonStringArray(Skipped));
	Out->SetArrayField(TEXT("identical"), ExactGroups);
	Out->SetArrayField(TEXT("sameExceptParameterDefaults"), ParentGroups);
	Out->SetNumberField(TEXT("shaderMapsSavedByMerging"), ExactSaved);
	Out->SetNumberField(TEXT("shaderMapsSavedAsInstances"), StructuralSaved);
	Out->SetNumberField(TEXT("staticSwitches"), SwitchCount);
	Out->SetArrayField(TEXT("redundantStaticSwitches"), Switches);
	TSharedPtr<FJsonObject> Saturation = MakeShared<FJsonObject>();
	Saturation->SetStringField(TEXT("stop"), ExactReport.StopText());
	Saturation->SetNumberField(TEXT("eNodes"), ExactReport.Nodes);
	Saturation->SetNumberField(TEXT("eClasses"), ExactReport.Classes);
	Saturation->SetNumberField(TEXT("seconds"), ExactReport.Seconds + StructuralReport.Seconds);
	Out->SetObjectField(TEXT("saturation"), Saturation);
	Bridge->SendAutomationResponse(Socket, RequestId, true,
		FString::Printf(TEXT("%d material(s): %d identical group(s) (%d shader map(s) to save), %d group(s) equal up to parameter defaults, %d of %d static switch(es) select nothing."),
			ExactReads.Num(), ExactGroups.Num(), ExactSaved, ParentGroups.Num(), Switches.Num(), SwitchCount), Out);
	return true;
}
} // namespace McpMaterialEGraph
