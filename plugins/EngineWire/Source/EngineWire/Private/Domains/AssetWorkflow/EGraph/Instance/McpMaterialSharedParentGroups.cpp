// Copyright (c) 2025 EngineWire Contributors
//
// share_material_parents' grouping: each group's first material, lowered as a pattern over its constants, is e-matched
// against every material left with the same shader settings in the one saturated e-graph.

#include "Domains/AssetWorkflow/EGraph/Instance/McpMaterialSharedParentShare.h"

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLive.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMaterial.h"
#include "Materials/Material.h"

namespace McpMaterialEGraph
{
namespace
{
// The first setting two settings texts (name=value;...) disagree on.
FString FirstDifference(const FString& A, const FString& B)
{
	TArray<FString> Left, Right;
	A.ParseIntoArray(Left, TEXT(";"));
	B.ParseIntoArray(Right, TEXT(";"));
	for (int32 Index = 0; Index < FMath::Min(Left.Num(), Right.Num()); ++Index)
	{
		if (Left[Index] != Right[Index])
		{
			return Left[Index].Left(120) + TEXT(" / ") + Right[Index].Left(120);
		}
	}
	return TEXT("different settings");
}
} // namespace

void GroupMaterials(const TArray<FRead>& Reads, const FMcpEGraph& Graph, bool bExplain, TArray<FGroup>& OutGroups, TArray<FString>& OutUnmatched,
	TArray<FString>& OutSkipped, int64& OutSteps)
{
	TArray<bool> Taken;
	Taken.Init(false, Reads.Num());
	FString Error;
	for (int32 First = 0; First < Reads.Num(); ++First)
	{
		if (Taken[First])
		{
			continue;
		}
		IMcpGraphIrAdapter* Adapter = IMcpGraphIrAdapter::Find(*Reads[First].Material);
		FMcpIrDocument Document;
		FSitePattern Pattern;
		if (!Adapter || !Adapter->Export(*Reads[First].Material, Document, Error) || !LowerPattern(Document, LiveWidths(*Reads[First].Material), Pattern, Error))
		{
			OutSkipped.Add(FString::Printf(TEXT("%s: %s"), *Reads[First].Material->GetPathName(), *Error));
			continue;
		}
		FGroup Group;
		Group.First = First;
		for (int32 Other = First; Other < Reads.Num(); ++Other)
		{
			if (Taken[Other])
			{
				continue;
			}
			if (Reads[Other].Settings != Reads[First].Settings)
			{
				if (bExplain)
				{
					OutUnmatched.Add(FString::Printf(TEXT("%s against %s: shader settings differ (%s)"), *Reads[Other].Material->GetName(),
						*Reads[First].Material->GetName(), *FirstDifference(Reads[First].Settings, Reads[Other].Settings)));
				}
				continue;
			}
			FSiteMatch Match = MatchPattern(Pattern, Graph, Reads[Other].Lowering);
			OutSteps += Match.Steps;
			if (Match.bMatched)
			{
				Group.Members.Add(Other);
				Group.Matches.Add(MoveTemp(Match));
			}
			else if (bExplain)
			{
				OutUnmatched.Add(FString::Printf(TEXT("%s against %s: %s"), *Reads[Other].Material->GetName(), *Reads[First].Material->GetName(), *Match.Why));
			}
		}
		if (Group.Members.Num() >= 2)
		{
			for (int32 Member : Group.Members)
			{
				Taken[Member] = true;
			}
			OutGroups.Add(MoveTemp(Group));
		}
	}
}
} // namespace McpMaterialEGraph
