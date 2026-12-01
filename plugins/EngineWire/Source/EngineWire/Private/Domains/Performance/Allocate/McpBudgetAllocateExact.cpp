// Copyright (c) 2025 EngineWire Contributors
//
// allocate_budgets over variant materials solved exactly (McpBudgetAllocate.h): the e-graph's extraction as an
// answer-set program, with what an extraction alone cannot say. A drop's loss is not a node's own: it is each use's,
// and a use counts only while its slot group picks the candidate drawing it, so the texture's one drop is shared by
// every material that samples it and its loss follows the picks. The program picks one candidate per group, one drop
// per texture and one LOD drop per mesh; a texture is paid while it is pinned or a picked material samples it; each
// budget is a hard sum; the minimised cost is the swaps' losses, every counted use's loss at its texture's drop and the
// meshes' losses. Integer weights: losses at a thousandth unless the largest term would pass a billion, budgets in
// millionths of their limit, each use rounded down, so every plan within the budgets stays within them here and the
// optimum here bounds the true one from below (less the loss rounding: half a unit per term each way, so a unit per
// term between two picks).

#include "Domains/Performance/Allocate/McpBudgetAllocate.h"

#include "McpAsp.h"

namespace McpBudgetAllocate
{
bool ExactVariants(const FProblem& Problem, const FPlan& Hint, double BudgetSeconds, FPlan& OutPlan, double& OutBound, FString& OutNote)
{
	OutBound = 0.0;
	const TArray<FRow> Rows = RowsOf(Problem);
	double Largest = 0.0;
	int32 Terms = Problem.Groups.Num() + Problem.Meshes.Num();
	for (const FTexture& Texture : Problem.Textures)
	{
		Terms += Texture.Uses.Num();
		for (int32 Use = 0; Use < Texture.Uses.Num(); ++Use)
		{
			Largest = FMath::Max(Largest, UseLossAt(Texture, Use, MaxDrop(Texture), Problem.TexelTarget));
		}
	}
	for (const FSlotGroup& Group : Problem.Groups)
	{
		for (const double Swap : Group.SwapLoss)
		{
			Largest = FMath::Max(Largest, Swap);
		}
	}
	for (const FMesh& Mesh : Problem.Meshes)
	{
		Largest = FMath::Max(Largest, MeshLossAt(Mesh, MeshMaxDrop(Mesh), Problem.MeshTarget));
	}
	const double Scale = Largest > 0.0 ? FMath::Min(1000.0, 1e9 / Largest) : 1000.0;
	const auto Weight = [Scale](double Loss) { return FMath::RoundToInt64(FMath::Max(0.0, Loss) * Scale); };
	const auto Units = [&Rows](int32 Row, double Use) { return FMath::FloorToInt64(Use / FMath::Max(Rows[Row].Limit, 1e-9) * 1e6); };

	TStringBuilder<65536> Program;
	for (int32 Row = 0; Row < Rows.Num(); ++Row)
	{
		Program << TEXT("lim(") << Row << TEXT(',') << Units(Row, Rows[Row].Limit) << TEXT(").\n");
	}
	int32 UseId = 0;
	for (int32 T = 0; T < Problem.Textures.Num(); ++T)
	{
		const FTexture& Texture = Problem.Textures[T];
		Program << TEXT("tex(") << T << TEXT(").\n");
		if (Texture.bPinned || Problem.Groups.IsEmpty())
		{
			Program << TEXT("pinned(") << T << TEXT(").\n");
		}
		for (int32 Drop = 0; Drop <= MaxDrop(Texture); ++Drop)
		{
			Program << TEXT("tdrop(") << T << TEXT(',') << Drop << TEXT(").\n");
			for (int32 Row = 0; Row < Rows.Num(); ++Row)
			{
				if (const int64 B = Units(Row, TextureUse(Problem, Rows[Row], T, Drop)))
				{
					Program << TEXT("tr(") << Row << TEXT(',') << T << TEXT(',') << Drop << TEXT(',') << B << TEXT(").\n");
				}
			}
		}
		for (int32 Use = 0; Use < Texture.Uses.Num(); ++Use, ++UseId)
		{
			const FUse& Of = Texture.Uses[Use];
			Program << TEXT("use(") << UseId << TEXT(',') << T << TEXT(',') << Of.Group << TEXT(',') << Of.Candidate << TEXT(").\n");
			for (int32 Drop = 0; Drop <= MaxDrop(Texture); ++Drop)
			{
				if (const int64 K = Weight(UseLossAt(Texture, Use, Drop, Problem.TexelTarget)))
				{
					Program << TEXT("uloss(") << UseId << TEXT(',') << Drop << TEXT(',') << K << TEXT(").\n");
				}
			}
		}
		if (Hint.Drops.IsValidIndex(T))
		{
			Program << TEXT("hdrop(") << T << TEXT(',') << Hint.Drops[T] << TEXT(").\n");
		}
	}
	for (int32 G = 0; G < Problem.Groups.Num(); ++G)
	{
		const FSlotGroup& Group = Problem.Groups[G];
		for (int32 C = 0; C < Group.Candidates.Num(); ++C)
		{
			const int32 M = Group.Candidates[C];
			Program << TEXT("grp(") << G << TEXT(',') << C << TEXT(',') << M << TEXT(").\n");
			if (const int64 K = Group.SwapLoss.IsValidIndex(C) ? Weight(Group.SwapLoss[C]) : 0)
			{
				Program << TEXT("swap(") << G << TEXT(',') << C << TEXT(',') << K << TEXT(").\n");
			}
		}
		Program << TEXT("hpick(") << G << TEXT(',') << (Hint.Picks.IsValidIndex(G) ? Hint.Picks[G] : 0) << TEXT(").\n");
	}
	for (int32 M = 0; M < Problem.Materials.Num(); ++M)
	{
		for (const int32 T : Problem.Materials[M].Textures)
		{
			Program << TEXT("mtex(") << M << TEXT(',') << T << TEXT(").\n");
		}
	}
	for (int32 M = 0; M < Problem.Meshes.Num(); ++M)
	{
		const FMesh& Mesh = Problem.Meshes[M];
		Program << TEXT("mesh(") << M << TEXT(").\n");
		for (int32 Drop = 0; Drop <= MeshMaxDrop(Mesh); ++Drop)
		{
			Program << TEXT("mdrop(") << M << TEXT(',') << Drop << TEXT(").\n");
			if (const int64 K = Weight(MeshLossAt(Mesh, Drop, Problem.MeshTarget)))
			{
				Program << TEXT("mloss(") << M << TEXT(',') << Drop << TEXT(',') << K << TEXT(").\n");
			}
			for (int32 Row = 0; Row < Rows.Num(); ++Row)
			{
				if (const int64 B = Units(Row, MeshUse(Problem, Rows[Row], M, Drop)))
				{
					Program << TEXT("mr(") << Row << TEXT(',') << M << TEXT(',') << Drop << TEXT(',') << B << TEXT(").\n");
				}
			}
		}
		if (Hint.MeshDrops.IsValidIndex(M))
		{
			Program << TEXT("hmd(") << M << TEXT(',') << Hint.MeshDrops[M] << TEXT(").\n");
		}
	}
	Program << TEXT(
		"1 { pick(G,C) : grp(G,C,_) } 1 :- grp(G,_,_).\n"
		"1 { drop(T,D) : tdrop(T,D) } 1 :- tex(T).\n"
		"1 { md(M,D) : mdrop(M,D) } 1 :- mesh(M).\n"
		"used(T) :- pinned(T).\n"
		"used(T) :- pick(G,C), grp(G,C,M), mtex(M,T).\n"
		"act(U) :- use(U,_,-1,_).\n"
		"act(U) :- use(U,_,G,C), pick(G,C).\n"
		":- lim(R,L), #sum { B,t,T : drop(T,D), used(T), tr(R,T,D,B) ; B,m,M : md(M,D), mr(R,M,D,B) } > L.\n"
		"#minimize { K,u,U : act(U), use(U,T,_,_), used(T), drop(T,D), uloss(U,D,K) ; K,s,G : pick(G,C), swap(G,C,K) ; K,m,M : md(M,D), mloss(M,D,K) }.\n"
		"#heuristic pick(G,C) : hpick(G,C). [10,true]\n"
		"#heuristic drop(T,D) : hdrop(T,D). [10,true]\n"
		"#heuristic md(M,D) : hmd(M,D). [10,true]\n"
		"#show pick/2. #show drop/2. #show md/2.\n");
	McpAsp::FRequest Request;
	Request.Program = FString(Program.ToString());
	Request.MaxModels = 0;
	Request.BudgetSeconds = BudgetSeconds;
	Request.Options = {TEXT("--heuristic=Domain"), TEXT("--opt-mode=opt")};
	const McpAsp::FResult Result = McpAsp::Solve(Request);
	if (Result.Models.IsEmpty())
	{
		OutNote = Result.Outcome == McpAsp::EOutcome::Error ? Result.Error
			: Result.Outcome == McpAsp::EOutcome::Unsat ? FString(TEXT("no pick fits the budgets"))
			: FString(TEXT("the exact search found no pick within its time"));
		return false;
	}
	OutPlan = FPlan();
	OutPlan.Drops.SetNum(Problem.Textures.Num());
	for (int32 T = 0; T < Problem.Textures.Num(); ++T)
	{
		OutPlan.Drops[T] = Problem.Textures[T].LODBias;
	}
	OutPlan.MeshDrops.Init(0, Problem.Meshes.Num());
	OutPlan.Picks.Init(0, Problem.Groups.Num());
	for (const McpAsp::FAtom& Atom : Result.Models.Last())
	{
		if (Atom.Args.Num() != 2)
		{
			continue;
		}
		const int32 At = FCString::Atoi(*Atom.Args[0]), Value = FCString::Atoi(*Atom.Args[1]);
		TArray<int32>& Into = Atom.Name == TEXT("pick") ? OutPlan.Picks : Atom.Name == TEXT("drop") ? OutPlan.Drops : OutPlan.MeshDrops;
		if (Into.IsValidIndex(At))
		{
			Into[At] = Value;
		}
	}
	Price(Problem, OutPlan);
	if (Result.bTimedOut)
	{
		OutNote = FString::Printf(TEXT("the exact search ran out of its %.0f s before proving its best pick optimal"), BudgetSeconds);
		return true;
	}
	OutBound = FMath::Max(0.0, OutPlan.Loss - Terms / Scale);
	return true;
}
} // namespace McpBudgetAllocate
