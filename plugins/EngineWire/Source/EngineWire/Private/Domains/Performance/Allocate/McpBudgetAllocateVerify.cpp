// Copyright (c) 2025 EngineWire Contributors
//
// allocate_budgets' plans (McpBudgetAllocateCall.h): the full-detail plan, the multiple-choice allocation, the e-graph
// allocation over variant materials (the same as the first when there are none) and the per-asset caps, solved once;
// and, with measure, each plan set whole on the level so its loss is rendered jointly. A measured loss is each drop's
// alone, and their sum misjudges drops that meet on the same pixels: the joint render is what the reply reports and
// what picks between the two allocations.

#include "Domains/Performance/Allocate/McpBudgetAllocateCall.h"

#include "Async/Async.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Texture2D.h"

namespace McpBudgetAllocate
{
void SolvePlans(FCall& Call)
{
	const FProblem& Problem = Call.Problem;
	FPlan Full;
	Full.Drops.Init(0, Problem.Textures.Num());
	Full.MeshDrops.Init(0, Problem.Meshes.Num());
	Price(Problem, Full);
	const FPlan Independent = Full.bFits ? Full : Allocate(Problem);
	const bool bVariants = !Full.bFits && CountVariants(Problem) > 0;
	Call.Plans = {Full, Independent, bVariants ? AllocateVariants(Problem, Independent) : Independent, Full.bFits ? Full : CapAt(Problem)};
	Call.Joint.Init(-1.0, Call.Plans.Num());
	Call.bSolved = true;
}

void SolvePlansAsync(const TSharedRef<FCall>& Call, TUniqueFunction<void()> Then)
{
	Async(EAsyncExecution::ThreadPool, [Call, Then = MoveTemp(Then)]() mutable
	{
		SolvePlans(*Call);
		AsyncTask(ENamedThreads::GameThread, MoveTemp(Then));
	});
}

TArray<int32> PlansToRender(const FCall& Call)
{
	TArray<int32> Out;
	if (Call.Plans.IsEmpty() || Call.Plans[0].bFits)
	{
		return Out;
	}
	for (int32 At = 1; At < Call.Plans.Num(); ++At)
	{
		const bool bSame = At == 2 && Call.Plans[2].ExtractRounds == 0; // no variants: the multiple-choice plan again
		if (Call.Plans[At].bFits && !bSame)
		{
			Out.Add(At);
		}
	}
	return Out;
}

void SetTextureDrop(const FProblem& Problem, int32 At, int32 Drop)
{
	UTexture2D* Texture = Problem.Textures[At].Texture.Get();
	if (Texture && Texture->LODBias != Drop)
	{
		Texture->LODBias = Drop;
		Texture->UpdateResource();
	}
}

void SetMeshDrop(const FProblem& Problem, const FHeldComponents& Components, int32 At, int32 Drop)
{
	const TArray<FHeldComponent>* Held = Components.Find(At);
	for (int32 Each = 0; Held && Each < Held->Num(); ++Each)
	{
		UStaticMeshComponent* Component = (*Held)[Each].Component.Get();
		// What it draws no finer than now: its override once a step set one, else the mesh's MinLOD.
		const int32 Floor = Component && Component->bOverrideMinLOD ? Component->MinLOD : Problem.Meshes[At].MinLOD;
		if (Component && Floor != Drop)
		{
			Component->bOverrideMinLOD = true;
			Component->MinLOD = Drop;
			Component->MarkRenderStateDirty();
		}
	}
}

void SetFullDetail(FProblem& Problem, const FHeldComponents& Components)
{
	for (int32 At = 0; At < Problem.Textures.Num(); ++At)
	{
		SetTextureDrop(Problem, At, 0);
	}
	for (int32 At = 0; At < Problem.Meshes.Num(); ++At)
	{
		SetMeshDrop(Problem, Components, At, 0);
	}
}

void SetPlan(FProblem& Problem, const FPlan& Plan, const FHeldComponents& Components, bool bOn)
{
	for (int32 At = 0; At < Problem.Textures.Num(); ++At)
	{
		// A texture no picked material samples is not drawn: it stays at full detail.
		const bool bUsed = !Plan.Used.IsValidIndex(At) || Plan.Used[At];
		SetTextureDrop(Problem, At, bOn && bUsed ? Plan.Drops[At] : 0);
	}
	for (int32 At = 0; At < Problem.Meshes.Num(); ++At)
	{
		SetMeshDrop(Problem, Components, At, bOn ? Plan.MeshDrops[At] : 0);
	}
	for (int32 At = 0; At < Plan.Picks.Num(); ++At)
	{
		if (Plan.Picks[At] > 0)
		{
			SetCandidate(Problem, At, bOn ? Plan.Picks[At] : INDEX_NONE);
		}
	}
}

void PutBack(const FProblem& Problem, const FHeldComponents& Components)
{
	for (int32 At = 0; At < Problem.Textures.Num(); ++At)
	{
		SetTextureDrop(Problem, At, Problem.Textures[At].LODBias);
	}
	for (const TPair<int32, TArray<FHeldComponent>>& Mesh : Components)
	{
		for (const FHeldComponent& Held : Mesh.Value)
		{
			UStaticMeshComponent* Component = Held.Component.Get();
			if (Component && ((Component->bOverrideMinLOD != 0) != Held.bOverrideMinLOD || Component->MinLOD != Held.MinLOD))
			{
				Component->bOverrideMinLOD = Held.bOverrideMinLOD;
				Component->MinLOD = Held.MinLOD;
				Component->MarkRenderStateDirty();
			}
		}
	}
}

void KeepMonotone(FProblem& Problem)
{
	// A drop measured lighter than a smaller one of the same asset is noise: each loses at least what the one before did.
	for (FTexture& Texture : Problem.Textures)
	{
		for (int32 Drop = 1; Drop < Texture.Measured.Num(); ++Drop)
		{
			Texture.Measured[Drop] = FMath::Max(Texture.Measured[Drop], Texture.Measured[Drop - 1]);
		}
	}
	for (FMesh& Mesh : Problem.Meshes)
	{
		for (int32 Drop = 1; Drop < Mesh.Measured.Num(); ++Drop)
		{
			Mesh.Measured[Drop] = FMath::Max(Mesh.Measured[Drop], Mesh.Measured[Drop - 1]);
		}
	}
	// What a render loses per unit the model says, over every drop rendered: the rate a use no render saw is priced at.
	double Rendered = 0.0, Model = 0.0;
	for (const FTexture& Texture : Problem.Textures)
	{
		for (int32 Drop = 1; Drop < Texture.Measured.Num(); ++Drop)
		{
			Rendered += Texture.Measured[Drop];
			Model += ModeledNow(Texture, Drop, Problem.TexelTarget);
		}
	}
	for (FTexture& Texture : Problem.Textures)
	{
		Texture.RenderedPerModeled = Model > 0.0 ? Rendered / Model : 0.0;
	}
}
} // namespace McpBudgetAllocate
