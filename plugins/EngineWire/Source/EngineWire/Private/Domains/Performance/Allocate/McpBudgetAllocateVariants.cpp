// Copyright (c) 2025 EngineWire Contributors
//
// allocate_budgets over variant materials (McpBudgetAllocate.h): the level as an e-graph. The root points at every slot
// group's class and every mesh's class (and at each pinned texture's). A slot group's class holds one node per candidate
// material, costing its rendered swap loss and pointing at that material's class; a material's class holds one node
// pointing at the texture classes it samples; a texture's class holds one leaf per mip drop; a mesh's class one leaf per
// LOD drop. A pick is an extraction (one node per class it reaches) and its cost the DAG cost: a texture several picked
// materials sample is paid once, and one no picked material samples is not paid at all, as the level then holds no
// reference to it. The budgets are priced by Lagrangian relaxation as in McpLagrangeChoice: at given prices a node costs
// its loss plus its priced use of each budget, the extraction is the pick of least priced cost (greedy over DAG cost
// sets), and subgradient steps on the budgets' overuse move the prices. A drop's loss depends on which groups draw the
// texture, so each round prices drops under the last round's picks; every pick is then priced exactly (Price) and the
// least loss that fits is kept. The exact solve (McpBudgetAllocateExact) then takes the incumbent as its start and,
// when it proves its optimum, gives the plan and the bound.

#include "Domains/Performance/Allocate/McpBudgetAllocate.h"

#include "McpEGraph.h"

namespace McpBudgetAllocate
{
namespace
{
const FName TextureOp(TEXT("tex"));
const FName MeshOp(TEXT("mesh"));
const FName PickOp(TEXT("pick"));
const FName MaterialOp(TEXT("mat"));
const FName SceneOp(TEXT("scene"));
constexpr int32 Slots = 64; // choices per class an FName number can hold apart

FMcpEClassId ClassOf(FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Nodes, FName Reason)
{
	for (int32 At = 1; At < Nodes.Num(); ++At)
	{
		Graph.Union(Nodes[0], Nodes[At], Reason);
	}
	return Nodes[0];
}

FMcpEClassId Build(const FProblem& Problem, FMcpEGraph& Graph)
{
	TArray<FMcpEClassId> Textures, Materials, Children, Nodes;
	for (int32 At = 0; At < Problem.Textures.Num(); ++At)
	{
		Nodes.Reset();
		for (int32 Drop = 0; Drop <= MaxDrop(Problem.Textures[At]) && Drop < Slots; ++Drop)
		{
			Nodes.Add(Graph.AddSym(FName(TextureOp, At * Slots + Drop + 1)));
		}
		Textures.Add(ClassOf(Graph, Nodes, TEXT("drop")));
		if (Problem.Textures[At].bPinned)
		{
			Children.Add(Textures.Last());
		}
	}
	for (int32 At = 0; At < Problem.Materials.Num(); ++At)
	{
		Nodes.Reset();
		for (const int32 Texture : Problem.Materials[At].Textures)
		{
			Nodes.Add(Textures[Texture]);
		}
		Materials.Add(Graph.AddOp(FName(MaterialOp, At + 1), Nodes));
	}
	for (int32 At = 0; At < Problem.Groups.Num(); ++At)
	{
		Nodes.Reset();
		const TArray<int32>& Candidates = Problem.Groups[At].Candidates;
		for (int32 Candidate = 0; Candidate < Candidates.Num() && Candidate < Slots; ++Candidate)
		{
			Nodes.Add(Graph.AddOp(FName(PickOp, At * Slots + Candidate + 1), {Materials[Candidates[Candidate]]}));
		}
		Children.Add(ClassOf(Graph, Nodes, TEXT("variant")));
	}
	for (int32 At = 0; At < Problem.Meshes.Num(); ++At)
	{
		Nodes.Reset();
		for (int32 Drop = 0; Drop <= MeshMaxDrop(Problem.Meshes[At]) && Drop < Slots; ++Drop)
		{
			Nodes.Add(Graph.AddSym(FName(MeshOp, At * Slots + Drop + 1)));
		}
		Children.Add(ClassOf(Graph, Nodes, TEXT("lod")));
	}
	Graph.Rebuild();
	const FMcpEClassId Root = Graph.AddOp(SceneOp, Children);
	Graph.Rebuild();
	return Root;
}

// A node's cost at the rows' prices: its loss (a drop's under Picks) and its priced use of every row.
FMcpNodeCost CostAt(const FProblem& Problem, const TArray<FRow>& Rows, const TArray<double>& Prices, const TArray<int32>& Picks)
{
	return [&Problem, &Rows, Prices, Picks](const FMcpEGraph&, const FMcpENode& Node) -> double {
		const FName Name = Node.IsSym() ? Node.Atom : Node.Op;
		const int32 Code = Name.GetNumber() - 1;
		const int32 At = Code / Slots, Choice = Code % Slots;
		const int32 Kind = Name.GetComparisonIndex() == TextureOp.GetComparisonIndex() ? 0 : Name.GetComparisonIndex() == MeshOp.GetComparisonIndex() ? 1 : Name.GetComparisonIndex() == PickOp.GetComparisonIndex() ? 2 : -1;
		if (Code < 0 || Kind < 0)
		{
			return 0.0;
		}
		if (Kind == 2)
		{
			const TArray<double>& Swap = Problem.Groups[At].SwapLoss;
			return Swap.IsValidIndex(Choice) ? Swap[Choice] : 0.0;
		}
		double Cost = Kind == 0 ? LossAt(Problem.Textures[At], Choice, Problem.TexelTarget, &Picks) : MeshLossAt(Problem.Meshes[At], Choice, Problem.MeshTarget);
		for (int32 Row = 0; Row < Rows.Num(); ++Row)
		{
			Cost += Prices[Row] * (Kind == 0 ? TextureUse(Problem, Rows[Row], At, Choice) : MeshUse(Problem, Rows[Row], At, Choice));
		}
		return Cost;
	};
}

// The plan an extraction picks: each class's chosen node read back; a texture it never reaches keeps its LODBias.
FPlan PlanOf(const FProblem& Problem, const FMcpExtraction& Pick)
{
	FPlan Plan;
	Plan.Drops.SetNum(Problem.Textures.Num());
	for (int32 At = 0; At < Problem.Textures.Num(); ++At)
	{
		Plan.Drops[At] = Problem.Textures[At].LODBias;
	}
	Plan.MeshDrops.Init(0, Problem.Meshes.Num());
	Plan.Picks.Init(0, Problem.Groups.Num());
	for (const TPair<FMcpEClassId, FMcpENode>& Chosen : Pick.Choice)
	{
		const FName Name = Chosen.Value.IsSym() ? Chosen.Value.Atom : Chosen.Value.Op;
		const int32 Code = Name.GetNumber() - 1;
		const int32 At = Code / Slots, Choice = Code % Slots;
		if (Code < 0)
		{
			continue;
		}
		if (Name.GetComparisonIndex() == TextureOp.GetComparisonIndex() && Plan.Drops.IsValidIndex(At))
		{
			Plan.Drops[At] = Choice;
		}
		else if (Name.GetComparisonIndex() == MeshOp.GetComparisonIndex() && Plan.MeshDrops.IsValidIndex(At))
		{
			Plan.MeshDrops[At] = Choice;
		}
		else if (Name.GetComparisonIndex() == PickOp.GetComparisonIndex() && Plan.Picks.IsValidIndex(At))
		{
			Plan.Picks[At] = Choice;
		}
	}
	Price(Problem, Plan);
	return Plan;
}

double DualOf(const FMcpExtraction& Pick, const TArray<FRow>& Rows, const TArray<double>& Prices)
{
	double Dual = Pick.DagCost;
	for (int32 K = 0; K < Rows.Num(); ++K)
	{
		Dual -= Prices[K] * Rows[K].Limit;
	}
	return Dual;
}
} // namespace

FPlan AllocateVariants(const FProblem& Problem, const FPlan& Start)
{
	FMcpEGraph Graph;
	const FMcpEClassId Roots[] = {Build(Problem, Graph)};
	const TArray<FRow> Rows = RowsOf(Problem);
	const int32 N = Rows.Num();
	TArray<double> Prices, Best;
	Prices.Init(0.0, N);
	for (int32 K = 0; K < N && K < Start.Prices.Num(); ++K)
	{
		Prices[K] = Start.Prices[K];
	}
	Best = Prices;
	FPlan Incumbent = Start;
	Incumbent.Picks.Init(0, Problem.Groups.Num());
	Price(Problem, Incumbent);
	TArray<int32> Picks = Incumbent.Picks;
	double BestDual = -DBL_MAX, Step = 1.0;
	int32 Rounds = 0;
	for (; Rounds < 60; ++Rounds)
	{
		const FMcpExtraction Pick = McpExtract(Graph, Roots, CostAt(Problem, Rows, Prices, Picks), EMcpExtractMode::GreedyDag, 2.0);
		if (!Pick.bOk)
		{
			break;
		}
		const FPlan Plan = PlanOf(Problem, Pick);
		Picks = Plan.Picks;
		if (Plan.bFits && Plan.Loss < Incumbent.Loss)
		{
			Incumbent = Plan;
		}
		// Dual value at these prices: a bound only when the extraction is exact; kept for the step size.
		const double Dual = DualOf(Pick, Rows, Prices);
		double Norm = 0.0;
		for (int32 K = 0; K < N; ++K)
		{
			Norm += FMath::Square((Plan.RowUse[K] - Rows[K].Limit) / Rows[K].Limit);
		}
		if (Dual > BestDual)
		{
			BestDual = Dual;
			Best = Prices;
		}
		else
		{
			Step *= 0.7;
		}
		if (Norm < 1e-12 || Step < 1e-4)
		{
			break;
		}
		// Polyak's step toward the incumbent's loss, in each budget's own scale.
		const double Gap = FMath::Max(Incumbent.Loss - Dual, 1e-9 * FMath::Max(1.0, Incumbent.Loss));
		for (int32 K = 0; K < N; ++K)
		{
			Prices[K] = FMath::Max(0.0, Prices[K] + Step * Gap / Norm * (Plan.RowUse[K] - Rows[K].Limit) / FMath::Square(Rows[K].Limit));
		}
	}
	// The exact solve, started from the incumbent: the optimum when it proves one, and with it the bound.
	FPlan Exact;
	double Bound = 0.0;
	FString Note;
	if (ExactVariants(Problem, Incumbent, 30.0, Exact, Bound, Note) && Exact.bFits && Exact.Loss < Incumbent.Loss)
	{
		Incumbent = Exact;
	}
	Incumbent.LowerBound = FMath::Min(Bound, Incumbent.Loss);
	Incumbent.BoundNote = Note;
	// Proven optimal there and within the budgets here, the exact pick is the optimum (to the weights' rounding).
	Incumbent.bOptimal = Note.IsEmpty() && Exact.bFits && Incumbent.Loss <= Exact.Loss + 1e-9 * FMath::Max(1.0, Exact.Loss);
	Incumbent.Prices = Best;
	Incumbent.ExtractRounds = Rounds + 1;
	Incumbent.Rounds = Start.Rounds;
	return Incumbent;
}
} // namespace McpBudgetAllocate
