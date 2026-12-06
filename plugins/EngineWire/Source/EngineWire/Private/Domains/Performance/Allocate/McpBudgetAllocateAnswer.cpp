// Copyright (c) 2025 EngineWire Contributors
//
// allocate_budgets' answer (McpBudgetAllocateCall.h): the gathered problem solved both ways (the allocation and the
// per-asset caps), the reply, and with apply the chosen plan's LODBias on each texture and MinLOD on each mesh set as one
// undo step. A texture costs its bytes whatever LOD its meshes draw: the streamer wants a texture's mips by each
// component's bounds and the slot's UV density, every slot of the component, so a coarser LOD frees none of them. A
// slot drawing a variant material does free them once no drawn material samples them (McpBudgetAllocateGroups), so
// with variants the allocation is the e-graph's (McpBudgetAllocateVariants) and apply sets those slots too.

#include "Domains/Performance/Allocate/McpBudgetAllocateCall.h"
#include "Domains/Performance/Allocate/McpBudgetAllocateReply.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "ScopedTransaction.h"

namespace McpBudgetAllocate
{
namespace
{
int32 Apply(const FProblem& Problem, const FPlan& Plan, int32& OutMeshes, int32& OutSlots)
{
	const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "AllocateBudgets", "Allocate memory budgets"));
	int32 Changed = 0;
	for (int32 At = 0; At < Problem.Textures.Num(); ++At)
	{
		UTexture2D* Texture = Problem.Textures[At].Texture.Get();
		// A texture no picked material samples is left as it is (the plan does not bound its drop), and a LODBias the
		// user set above the plan's is kept: lowering it would spend memory the budget did not ask for.
		const bool bUnused = Plan.Used.IsValidIndex(At) && !Plan.Used[At];
		if (Texture && !bUnused && Plan.Drops[At] > Texture->LODBias)
		{
			Texture->SetFlags(RF_Transactional); // an imported asset may lack it, and its change would leave no undo step
			Texture->Modify();
			Texture->LODBias = Plan.Drops[At];
			Texture->PostEditChange();
			++Changed;
		}
	}
	for (int32 At = 0; At < Problem.Groups.Num() && At < Plan.Picks.Num(); ++At)
	{
		const FSlotGroup& Group = Problem.Groups[At];
		UMaterialInterface* Material = Plan.Picks[At] > 0 ? Problem.Materials[Group.Candidates[Plan.Picks[At]]].Material.Get() : nullptr;
		for (const TWeakObjectPtr<UStaticMeshComponent>& Weak : Material ? Group.Components : TArray<TWeakObjectPtr<UStaticMeshComponent>>())
		{
			if (UStaticMeshComponent* Component = Weak.Get())
			{
				Component->Modify();
				Component->SetMaterial(Group.Slot, Material);
				++OutSlots;
			}
		}
	}
	OutMeshes = 0;
	for (int32 At = 0; At < Problem.Meshes.Num(); ++At)
	{
		UStaticMesh* Mesh = Problem.Meshes[At].Mesh.Get();
		// As for textures, a MinLOD the user set above the plan's is kept.
		if (Mesh && Plan.MeshDrops[At] > Mesh->GetDefaultMinLOD())
		{
			Mesh->SetFlags(RF_Transactional);
			Mesh->Modify();
			Mesh->SetMinLODIdx(Plan.MeshDrops[At]);
			Mesh->PostEditChange();
			++OutMeshes;
		}
	}
	return Changed;
}
} // namespace

void Answer(UEngineWireSubsystem& Subsystem, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, FCall& Call)
{
	FProblem& Problem = Call.Problem;
	const TArray<FView>& Views = Call.Sight.Views;
	const FString& Strategy = Call.Strategy;
	const double TextureMB = Call.TextureMB, MeshMB = Call.MeshMB, AssetMB = Call.AssetMB;
	const double Texels = Call.Texels, Detail = Call.Detail;
	const bool bApply = Call.bApply;
	FString Message;
	if (!Call.bSolved)
	{
		SolvePlans(Call);
	}
	const FPlan& Full = Call.Plans[0];
	const FPlan& Independent = Call.Plans[1];
	const FPlan& Capped = Call.Plans[3];
	const bool bVariants = Call.Plans[2].ExtractRounds > 0;
	// Rendered whole, the plan with variants and the one without are judged by that render, not the sum of their drops.
	const bool bRenderedBoth = Call.Joint[1] >= 0.0 && Call.Joint[2] >= 0.0;
	const int32 Pick = bVariants && bRenderedBoth && Call.Joint[1] < Call.Joint[2] ? 1 : 2;
	const FPlan& Allocated = Call.Plans[Pick];
	const FPlan& Chosen = Strategy == TEXT("cap") ? Capped : Allocated;
	// Whether any plan fits at all (every texture at its smallest, every mesh at its last LOD): the solver stops its
	// exact search without a feasible pick, so a plan that does not fit does not show that none does.
	FPlan Smallest;
	for (const FTexture& Texture : Problem.Textures)
	{
		Smallest.Drops.Add(MaxDrop(Texture));
	}
	for (const FMesh& Mesh : Problem.Meshes)
	{
		Smallest.MeshDrops.Add(MeshMaxDrop(Mesh));
	}
	Price(Problem, Smallest);
	// Rendered, a loss is squared error over the views' pixels: per pixel of them, it reads as their mean squared error.
	double Pixels = 0.0;
	for (const FView& View : Views)
	{
		Pixels += double(View.Size.X) * View.Size.Y;
	}
	const double Wanted = Call.bMeasure ? FMath::Max(Pixels, 1.0) : WantedArea(Problem);

	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetNumberField(TEXT("budgetMB"), TextureMB);
	Out->SetStringField(TEXT("budgetSource"), Call.TextureSource);
	Out->SetNumberField(TEXT("meshBudgetMB"), MeshMB);
	Out->SetStringField(TEXT("meshBudgetSource"), Call.MeshSource);
	Out->SetNumberField(TEXT("assetBudgetMB"), AssetMB);
	Out->SetStringField(TEXT("assetBudgetSource"), Call.AssetSource);
	Out->SetNumberField(TEXT("texelsPerMetre"), McpRoundTo(Problem.TexelTarget, 100.0));
	Out->SetStringField(TEXT("texelsPerMetreSource"), !Views.IsEmpty() ? TEXT("views") : Texels <= 0.0 ? TEXT("median of the level's surfaces") : TEXT("manifest or request"));
	Out->SetNumberField(TEXT("trianglesPerMetre"), McpRoundTo(Problem.MeshTarget, 100.0));
	Out->SetStringField(TEXT("trianglesPerMetreSource"), !Views.IsEmpty() ? TEXT("views") : Detail <= 0.0 ? TEXT("median of the level's surfaces") : TEXT("request"));
	Out->SetArrayField(TEXT("views"), ViewsJson(Views));
	Out->SetStringField(TEXT("viewSource"), Views.IsEmpty() ? TEXT("none") : *Call.ViewSource);
	if (!Call.ViewBudgetsSkipped.IsEmpty())
	{
		Out->SetStringField(TEXT("viewBudgetsSkipped"), Call.ViewBudgetsSkipped);
	}
	Out->SetNumberField(TEXT("sightTraces"), Call.Sight.Traces);
	Out->SetNumberField(TEXT("sightHidden"), Call.Sight.Hidden);
	Out->SetStringField(TEXT("loss"), Call.bMeasure ? TEXT("rendered") : Views.IsEmpty() ? TEXT("density") : TEXT("views"));
	Out->SetNumberField(TEXT("measureCaptures"), Call.Captures);
	Out->SetNumberField(TEXT("measureSeconds"), McpRoundTo(Call.MeasureSeconds, 10.0));
	Out->SetNumberField(TEXT("trianglesPerViewBudget"), Call.TrianglesPerView);
	Out->SetNumberField(TEXT("drawCallsPerViewBudget"), Call.DrawCallsPerView);
	Out->SetNumberField(TEXT("frameTimeMsBudget"), Call.FrameMs);
	Out->SetNumberField(TEXT("textures"), Problem.Textures.Num());
	Out->SetNumberField(TEXT("meshes"), Problem.Meshes.Num());
	Out->SetNumberField(TEXT("notBuilt"), Call.NotBuilt);
	Out->SetNumberField(TEXT("fullMemoryMB"), McpRoundTo(Full.Bytes / BytesPerMB, 100.0));
	Out->SetNumberField(TEXT("fullMeshMemoryMB"), McpRoundTo(Full.MeshBytes / BytesPerMB, 100.0));
	Out->SetNumberField(TEXT("fixedMeshMemoryMB"), McpRoundTo(Call.FixedMeshBytes / BytesPerMB, 100.0));
	Out->SetNumberField(TEXT("fixedSoundMemoryMB"), McpRoundTo(Call.FixedSoundBytes / BytesPerMB, 100.0));
	Out->SetBoolField(TEXT("fitsAlready"), Full.bFits);
	Out->SetBoolField(TEXT("smallestFits"), Smallest.bFits);
	TSharedPtr<FJsonObject> Alloc = PlanJson(Problem, Allocated, Wanted);
	Alloc->SetNumberField(TEXT("lowerBoundAreaM2"), McpRoundTo(Allocated.LowerBound, 1000.0));
	Alloc->SetNumberField(TEXT("rounds"), Allocated.Rounds);
	Alloc->SetBoolField(TEXT("provenOptimal"), Allocated.bOptimal);
	if (!Allocated.BoundNote.IsEmpty())
	{
		Alloc->SetStringField(TEXT("lowerBoundNote"), Allocated.BoundNote);
	}
	Alloc->SetStringField(TEXT("solver"), bVariants && Pick == 2 ? TEXT("egraph") : TEXT("choice"));
	Alloc->SetNumberField(TEXT("extractionRounds"), Allocated.ExtractRounds);
	Alloc->SetNumberField(TEXT("variantsOffered"), CountVariants(Problem));
	Alloc->SetNumberField(TEXT("slotGroups"), Problem.Groups.Num());
	Alloc->SetNumberField(TEXT("materialsSwapped"), Allocated.Swaps);
	Alloc->SetNumberField(TEXT("swapLoss"), McpRoundTo(Allocated.SwapLoss, 1000.0));
	Alloc->SetNumberField(TEXT("lossWithoutVariants"), McpRoundTo(Independent.Loss, 1000.0));
	Alloc->SetArrayField(TEXT("swaps"), SwapsJson(Problem, Allocated, Call.Limit));
	Alloc->SetNumberField(TEXT("renderedJointLoss"), McpRoundTo(Call.Joint[Pick], 1000.0));
	Alloc->SetNumberField(TEXT("renderedJointLossWithoutVariants"), McpRoundTo(Call.Joint[1], 1000.0));
	Alloc->SetNumberField(TEXT("renderedJointLossWithVariants"), McpRoundTo(Call.Joint[2], 1000.0));
	Alloc->SetStringField(TEXT("pickedBy"), !bVariants ? TEXT("only plan") : bRenderedBoth ? TEXT("rendered joint loss") : TEXT("summed loss"));
	Out->SetObjectField(TEXT("allocation"), Alloc);
	if (bVariants && Pick != 2)
	{
		// The e-graph plan the render turned down, with its own bound, so the caller sees what was weighed.
		const FPlan& Graph = Call.Plans[2];
		TSharedPtr<FJsonObject> Declined = PlanJson(Problem, Graph, Wanted);
		Declined->SetNumberField(TEXT("lowerBoundAreaM2"), McpRoundTo(Graph.LowerBound, 1000.0));
		Declined->SetBoolField(TEXT("provenOptimal"), Graph.bOptimal);
		if (!Graph.BoundNote.IsEmpty())
		{
			Declined->SetStringField(TEXT("lowerBoundNote"), Graph.BoundNote);
		}
		Declined->SetNumberField(TEXT("materialsSwapped"), Graph.Swaps);
		Declined->SetNumberField(TEXT("swapLoss"), McpRoundTo(Graph.SwapLoss, 1000.0));
		Declined->SetArrayField(TEXT("swaps"), SwapsJson(Problem, Graph, Call.Limit));
		Declined->SetNumberField(TEXT("renderedJointLoss"), McpRoundTo(Call.Joint[2], 1000.0));
		Declined->SetArrayField(TEXT("changes"), Changes(Problem, Graph, Call.Limit));
		Out->SetObjectField(TEXT("egraphPlanDeclined"), Declined);
	}
	TSharedPtr<FJsonObject> Cap = PlanJson(Problem, Capped, Wanted);
	Cap->SetNumberField(TEXT("maxTextureSize"), Capped.Cap);
	Cap->SetNumberField(TEXT("maxTrianglesPerMesh"), Capped.TriangleCap);
	Cap->SetNumberField(TEXT("renderedJointLoss"), McpRoundTo(Call.Joint[3], 1000.0));
	Out->SetObjectField(TEXT("cap"), Cap);
	if (!Full.bFits && Capped.Loss > 0.0)
	{
		Out->SetNumberField(TEXT("lossCutPercent"), McpRoundTo(100.0 * (Capped.Loss - Allocated.Loss) / Capped.Loss, 10.0));
	}
	Out->SetStringField(TEXT("strategy"), Strategy == TEXT("cap") ? TEXT("cap") : TEXT("allocate"));
	Out->SetArrayField(TEXT("changes"), Changes(Problem, Chosen, Call.Limit));
	int32 MeshesChanged = 0, SlotsChanged = 0;
	const int32 Changed = bApply && Chosen.bFits ? Apply(Problem, Chosen, MeshesChanged, SlotsChanged) : 0;
	Out->SetNumberField(TEXT("slotsChanged"), SlotsChanged);
	Out->SetBoolField(TEXT("applied"), bApply && Chosen.bFits);
	Out->SetNumberField(TEXT("texturesChanged"), Changed);
	Out->SetNumberField(TEXT("meshesChanged"), MeshesChanged);
	const double FullAll = (Full.Bytes + Full.MeshBytes) / BytesPerMB;
	Message = Full.bFits ? FString::Printf(TEXT("The level's %d textures and %d meshes take %.1f MB, within every budget: nothing to drop."), Problem.Textures.Num(), Problem.Meshes.Num(), FullAll)
		: !Chosen.bFits && !Smallest.bFits ? FString(TEXT("Even every texture at its smallest and every mesh at its last LOD exceeds a budget."))
		: !Chosen.bFits ? FString::Printf(TEXT("The %s found no plan within every budget, though one exists (every texture at its smallest and every mesh at its last LOD fits)%s. Nothing was applied."),
			Strategy == TEXT("cap") ? TEXT("per-asset caps") : TEXT("allocation"), Strategy != TEXT("cap") && Capped.bFits ? TEXT(" and the per-asset caps fit (strategy cap)") : TEXT(""))
		: FString::Printf(TEXT("%.1f MB of textures and meshes into the budgets: the allocation leaves the surfaces %.3f octaves short of the detail they want on average, the per-asset caps (%d px, %.0f triangles) %.3f.%s"),
			FullAll, Allocated.Loss / Wanted, Capped.Cap, Capped.TriangleCap, Capped.Loss / Wanted,
			bApply ? *FString::Printf(TEXT(" Applied the %s to %d textures, %d meshes and %d slots (one undo step)."), Strategy == TEXT("cap") ? TEXT("caps") : TEXT("allocation"), Changed, MeshesChanged, SlotsChanged) : TEXT(""));
	Subsystem.SendAutomationResponse(Socket, RequestId, true, Message, Out);
}
} // namespace McpBudgetAllocate
