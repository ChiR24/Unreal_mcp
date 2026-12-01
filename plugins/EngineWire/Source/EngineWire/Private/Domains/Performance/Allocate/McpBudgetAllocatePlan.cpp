// Copyright (c) 2025 EngineWire Contributors
//
// The two ways allocate_budgets fits the level's textures and meshes within the budgets (McpBudgetAllocate.h): the
// Lagrangian allocation of drops over every budget at once, and the per-asset caps it is measured against; and what
// each choice takes of each budget, memory and each view's triangles, draw calls and frame time.

#include "Domains/Performance/Allocate/McpBudgetAllocate.h"

#include "Foundation/Optimize/McpLagrangeChoice.h"

namespace McpBudgetAllocate
{
namespace
{
// What one use of a mesh draws in a view with Drop LODs dropped: the LOD the engine picks, never finer than Drop (than
// its own MinLOD, for a component that overrides the mesh's).
template <typename FPer>
double Drawn(const FMesh& Mesh, int32 View, int32 Drop, FPer Per)
{
	double Sum = 0.0;
	for (const FUse& Use : Mesh.Uses)
	{
		if (Use.ViewLods.IsValidIndex(View) && Use.ViewLods[View] != INDEX_NONE)
		{
			const int32 Floor = Use.OwnMinLOD != INDEX_NONE ? Use.OwnMinLOD : Drop;
			Sum += Per(FMath::Clamp(FMath::Max(Floor, int32(Use.ViewLods[View])), 0, MeshMaxDrop(Mesh)));
		}
	}
	return Sum;
}
} // namespace

const TCHAR* RowName(ERow Kind)
{
	switch (Kind)
	{
	case ERow::TextureMemory: return TEXT("textureMemory");
	case ERow::MeshMemory: return TEXT("meshMemory");
	case ERow::AssetMemory: return TEXT("assetMemory");
	case ERow::Triangles: return TEXT("triangles");
	case ERow::DrawCalls: return TEXT("drawCalls");
	default: return TEXT("frameMs");
	}
}

TArray<FRow> RowsOf(const FProblem& Problem)
{
	TArray<FRow> Rows;
	const auto Add = [&Rows](ERow Kind, int32 View, double Limit) {
		if (Limit > 0.0)
		{
			Rows.Add({Kind, View, Limit});
		}
	};
	Add(ERow::TextureMemory, INDEX_NONE, Problem.TextureBudget);
	Add(ERow::MeshMemory, INDEX_NONE, Problem.MeshBudget);
	Add(ERow::AssetMemory, INDEX_NONE, Problem.AssetBudget);
	const bool bFrame = Problem.FrameMs > 0.0 && (Problem.Frame.MsPerTriangle > 0.0 || Problem.Frame.MsPerDraw > 0.0);
	for (int32 View = 0; View < Problem.Views.Num(); ++View)
	{
		Add(ERow::Triangles, View, Problem.TrianglesPerView);
		Add(ERow::DrawCalls, View, Problem.DrawCallsPerView);
		// The time meshes may take: the budget less the base the model fits (a view over it with no mesh drawn cannot fit).
		Add(ERow::FrameMs, View, bFrame ? FMath::Max(1e-6, Problem.FrameMs - Problem.Frame.BaseMs) : 0.0);
	}
	return Rows;
}

double TextureUse(const FProblem& Problem, const FRow& Row, int32 At, int32 Drop)
{
	const bool bMemory = Row.Kind == ERow::TextureMemory || Row.Kind == ERow::AssetMemory;
	return bMemory ? BytesAt(Problem.Textures[At], Drop) : 0.0;
}

double MeshUse(const FProblem& Problem, const FRow& Row, int32 At, int32 Drop)
{
	const FMesh& Mesh = Problem.Meshes[At];
	const auto Triangles = [&Mesh](int32 Lod) { return Mesh.LodTriangles[Lod]; };
	const auto Draws = [&Mesh](int32 Lod) { return Mesh.LodSections.IsValidIndex(Lod) ? Mesh.LodSections[Lod] : 0.0; };
	switch (Row.Kind)
	{
	case ERow::MeshMemory:
	case ERow::AssetMemory: return MeshBytesAt(Mesh, Drop);
	case ERow::Triangles: return Drawn(Mesh, Row.View, Drop, Triangles);
	case ERow::DrawCalls: return Drawn(Mesh, Row.View, Drop, Draws);
	case ERow::FrameMs:
		return Problem.Frame.MsPerTriangle * Drawn(Mesh, Row.View, Drop, Triangles) + Problem.Frame.MsPerDraw * Drawn(Mesh, Row.View, Drop, Draws);
	default: return 0.0;
	}
}

void Price(const FProblem& Problem, FPlan& Plan)
{
	const TArray<FRow> Rows = RowsOf(Problem);
	Plan.RowUse.Init(0.0, Rows.Num());
	Plan.Bytes = Plan.MeshBytes = Plan.TextureLoss = Plan.MeshLoss = Plan.SwapLoss = 0.0;
	// A texture costs nothing once no picked material samples it: the level no longer references it.
	Plan.Used.Init(Problem.Groups.IsEmpty(), Problem.Textures.Num());
	for (int32 At = 0; At < Problem.Textures.Num(); ++At)
	{
		Plan.Used[At] |= Problem.Textures[At].bPinned;
	}
	Plan.Swaps = 0;
	for (int32 At = 0; At < Problem.Groups.Num(); ++At)
	{
		const FSlotGroup& Group = Problem.Groups[At];
		const int32 Pick = Plan.Picks.IsValidIndex(At) ? FMath::Clamp(Plan.Picks[At], 0, Group.Candidates.Num() - 1) : 0;
		Plan.SwapLoss += Group.SwapLoss.IsValidIndex(Pick) ? Group.SwapLoss[Pick] : 0.0;
		Plan.Swaps += Pick > 0 ? 1 : 0;
		for (const int32 Texture : Problem.Materials[Group.Candidates[Pick]].Textures)
		{
			Plan.Used[Texture] = true;
		}
	}
	const TArray<int32>* Picks = Plan.Picks.IsEmpty() ? nullptr : &Plan.Picks;
	for (int32 At = 0; At < Problem.Textures.Num(); ++At)
	{
		if (!Plan.Used[At])
		{
			continue;
		}
		Plan.Bytes += BytesAt(Problem.Textures[At], Plan.Drops[At]);
		Plan.TextureLoss += LossAt(Problem.Textures[At], Plan.Drops[At], Problem.TexelTarget, Picks);
		for (int32 Row = 0; Row < Rows.Num(); ++Row)
		{
			Plan.RowUse[Row] += TextureUse(Problem, Rows[Row], At, Plan.Drops[At]);
		}
	}
	for (int32 At = 0; At < Problem.Meshes.Num(); ++At)
	{
		Plan.MeshBytes += MeshBytesAt(Problem.Meshes[At], Plan.MeshDrops[At]);
		Plan.MeshLoss += MeshLossAt(Problem.Meshes[At], Plan.MeshDrops[At], Problem.MeshTarget);
		for (int32 Row = 0; Row < Rows.Num(); ++Row)
		{
			Plan.RowUse[Row] += MeshUse(Problem, Rows[Row], At, Plan.MeshDrops[At]);
		}
	}
	Plan.Loss = Plan.TextureLoss + Plan.MeshLoss + Plan.SwapLoss;
	Plan.bFits = true;
	for (int32 Row = 0; Row < Rows.Num(); ++Row)
	{
		Plan.bFits &= Plan.RowUse[Row] <= Rows[Row].Limit * (1.0 + 1e-9);
	}
}

FPlan Allocate(const FProblem& Problem)
{
	const TArray<FRow> Rows = RowsOf(Problem);
	TArray<double> Budgets;
	for (const FRow& Row : Rows)
	{
		Budgets.Add(Row.Limit);
	}
	TArray<McpLagrangeChoice::FGroup> Groups;
	for (int32 At = 0; At < Problem.Textures.Num(); ++At)
	{
		McpLagrangeChoice::FGroup& Group = Groups.AddDefaulted_GetRef();
		for (int32 Drop = 0; Drop <= MaxDrop(Problem.Textures[At]); ++Drop)
		{
			McpLagrangeChoice::FVariant& Variant = Group.Variants.Add_GetRef({LossAt(Problem.Textures[At], Drop, Problem.TexelTarget), {}});
			for (const FRow& Row : Rows)
			{
				Variant.Use.Add(TextureUse(Problem, Row, At, Drop));
			}
		}
	}
	for (int32 At = 0; At < Problem.Meshes.Num(); ++At)
	{
		McpLagrangeChoice::FGroup& Group = Groups.AddDefaulted_GetRef();
		for (int32 Drop = 0; Drop <= MeshMaxDrop(Problem.Meshes[At]); ++Drop)
		{
			McpLagrangeChoice::FVariant& Variant = Group.Variants.Add_GetRef({MeshLossAt(Problem.Meshes[At], Drop, Problem.MeshTarget), {}});
			for (const FRow& Row : Rows)
			{
				Variant.Use.Add(MeshUse(Problem, Row, At, Drop));
			}
		}
	}
	const McpLagrangeChoice::FResult Result = McpLagrangeChoice::Solve(Groups, Budgets);
	FPlan Plan;
	Plan.Drops.Append(Result.Pick.GetData(), Problem.Textures.Num());
	Plan.MeshDrops.Append(Result.Pick.GetData() + Problem.Textures.Num(), Problem.Meshes.Num());
	Plan.LowerBound = Result.LowerBound;
	Plan.Rounds = Result.Rounds;
	Plan.bOptimal = Result.bOptimal;
	Plan.Prices = Result.Prices;
	Price(Problem, Plan);
	return Plan;
}

FPlan CapAt(const FProblem& Problem)
{
	// Texture caps: every power of two from the largest side down. Mesh caps: every LOD's triangle count, largest first.
	int32 Largest = 1;
	for (const FTexture& Texture : Problem.Textures)
	{
		Largest = FMath::Max(Largest, Texture.Side);
	}
	TArray<double> TriangleCaps;
	for (const FMesh& Mesh : Problem.Meshes)
	{
		for (const double Triangles : Mesh.LodTriangles)
		{
			TriangleCaps.AddUnique(Triangles);
		}
	}
	TriangleCaps.Sort([](double L, double R) { return L > R; });
	if (TriangleCaps.IsEmpty())
	{
		TriangleCaps.Add(0.0);
	}
	FPlan Best, Plan;
	bool bHave = false;
	for (int32 Cap = int32(FMath::RoundUpToPowerOfTwo(uint32(Largest))); Cap >= 1; Cap /= 2)
	{
		Plan.Drops.Reset();
		for (const FTexture& Texture : Problem.Textures)
		{
			int32 Drop = 0;
			while ((Texture.Side >> Drop) > Cap && Drop < MaxDrop(Texture))
			{
				++Drop;
			}
			Plan.Drops.Add(Drop);
		}
		// The loosest triangle cap that fits with this texture cap: tighter ones only lose more.
		for (const double Triangles : TriangleCaps)
		{
			Plan.MeshDrops.Reset();
			for (const FMesh& Mesh : Problem.Meshes)
			{
				Plan.MeshDrops.Add(MeshDropForCap(Mesh, Triangles));
			}
			Plan.Cap = Cap;
			Plan.TriangleCap = Triangles;
			Price(Problem, Plan);
			if (Plan.bFits)
			{
				break;
			}
		}
		if (Plan.bFits && (!bHave || Plan.Loss < Best.Loss))
		{
			Best = Plan;
			bHave = true;
		}
		if (!bHave)
		{
			Best = Plan; // nothing fits yet: the tightest pair tried
		}
	}
	Best.LowerBound = Best.Loss;
	return Best;
}
} // namespace McpBudgetAllocate
