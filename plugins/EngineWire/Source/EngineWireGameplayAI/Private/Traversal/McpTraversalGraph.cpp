// Copyright (c) 2025 EngineWire Contributors
//
// The traversal graph. From each edge floor every edge floor of another platform within the farthest reach (a jump down
// to the bottom of the area at top speed) is weighed by the numbers; for each pair of platforms the three easiest
// take-offs at least two cells apart are swept, and a jump up whose arc meets the ledge is tried again with a run-up,
// taking off farther back on its own platform. Pairs with no clear hop keep their closest attempt for the report.

#include "Traversal/McpTraversal.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "FlowField/McpFlowFieldNav.h"

namespace McpTraversal
{
namespace
{
struct FCandidate
{
	int32 From = INDEX_NONE;
	int32 To = INDEX_NONE;
	double Effort = 0.0;
};

bool Worse(const FArc& A, const FArc& B)
{
	// A blocked arc came nearest; else the smaller shortfall, then the shorter hop.
	if ((A.Problem == TEXT("blocked")) != (B.Problem == TEXT("blocked")))
	{
		return B.Problem == TEXT("blocked");
	}
	return FMath::Abs(A.ShortCm - B.ShortCm) > 1.0 ? A.ShortCm > B.ShortCm : FVector::Dist2D(A.From, A.To) > FVector::Dist2D(B.From, B.To);
}
} // namespace

const FArc* FGraph::Between(int32 From, int32 To) const
{
	if (!Out.IsValidIndex(From))
	{
		return nullptr;
	}
	for (const int32 Edge : Out[From])
	{
		if (Ends[Edge].Value == To)
		{
			return &Edges[Edge];
		}
	}
	return nullptr;
}

FGraph Link(UWorld* World, const FSurvey& S)
{
	const FMoves& M = S.Moves;
	const FCollisionQueryParams Params = QueryParams(World);
	FGraph Graph;
	Graph.Out.SetNum(S.Platforms.Num());
	double Longest = 0.0;
	LandingSeconds(M.JumpCmS, -S.Area.GetSize().Z, M.GravityCmS2, Longest);
	const double ReachCm = M.SpeedCmS * Longest + S.CellCm;
	const int32 Reach = FMath::CeilToInt(ReachCm / S.CellCm);
	TMap<TPair<int32, int32>, TArray<FCandidate>> Kept;
	for (const FPlatform& Platform : S.Platforms)
	{
		for (const int32 From : Platform.Edge)
		{
			if (S.Deadline > 0.0 && FPlatformTime::Seconds() > S.Deadline)
			{
				Graph.bTimedOut = true;
				return Graph;
			}
			const FFloor& A = S.Floors[From];
			const int32 Cx = A.Cell % S.Width, Cy = A.Cell / S.Width;
			for (int32 Y = FMath::Max(Cy - Reach, 0); Y <= FMath::Min(Cy + Reach, S.Height - 1); ++Y)
			{
				for (int32 X = FMath::Max(Cx - Reach, 0); X <= FMath::Min(Cx + Reach, S.Width - 1); ++X)
				{
					for (const int32 To : S.ByCell[Y * S.Width + X])
					{
						const FFloor& B = S.Floors[To];
						if (B.Platform == A.Platform || B.Sides == 0xF)
						{
							continue;
						}
						const TPair<int32, int32> Pair(A.Platform, B.Platform);
						const double Across = FVector::Dist2D(A.At, B.At), Rise = B.At.Z - A.At.Z;
						double Seconds = 0.0;
						FArc Miss;
						Miss.From = A.At;
						Miss.To = B.At;
						if (!LandingSeconds(M.JumpCmS, Rise, M.GravityCmS2, Seconds))
						{
							Miss.Problem = TEXT("too_high");
							Miss.ShortCm = Rise - M.Apex();
						}
						else if (Across > M.SpeedCmS * Seconds)
						{
							Miss.Problem = TEXT("too_far");
							Miss.ShortCm = Across - M.SpeedCmS * Seconds;
						}
						if (!Miss.Problem.IsEmpty())
						{
							const FArc* Had = Graph.Nearest.Find(Pair);
							if (!Had || Worse(*Had, Miss))
							{
								Graph.Nearest.Add(Pair, Miss);
							}
							continue;
						}
						const double Effort = FMath::Max(Across / FMath::Max(Seconds * M.SpeedCmS, 1e-6), Rise > 0.0 ? Rise / FMath::Max(M.Apex(), 1e-6) : 0.0);
						TArray<FCandidate>& List = Kept.FindOrAdd(Pair);
						const int32 Near = List.IndexOfByPredicate([&](const FCandidate& C) { return FVector::Dist2D(S.Floors[C.From].At, A.At) < 2.0 * S.CellCm; });
						if (Near != INDEX_NONE)
						{
							List[Near] = Effort < List[Near].Effort ? FCandidate{From, To, Effort} : List[Near];
						}
						else
						{
							List.Add({From, To, Effort});
						}
						List.Sort([](const FCandidate& L, const FCandidate& R) { return L.Effort < R.Effort; });
						List.SetNum(FMath::Min(List.Num(), 3));
					}
				}
			}
		}
	}
	for (const TPair<TPair<int32, int32>, TArray<FCandidate>>& Pair : Kept)
	{
		FArc Found, First;
		for (const FCandidate& C : Pair.Value)
		{
			const FVector From = S.Floors[C.From].At, To = S.Floors[C.To].At;
			Found = Leap(World, M, From, To, Params);
			First = First.Problem.IsEmpty() && !First.bOk ? Found : First;
			// A run-up for a jump up that meets the ledge: farther back on the same platform, while the reach allows.
			const FVector Back = (From - To).GetSafeNormal2D() * S.CellCm;
			for (int32 Step = 1; !Found.bOk && Found.Problem == TEXT("blocked") && To.Z > From.Z && Step < 64; ++Step)
			{
				const int32 Floor = S.FloorNear(From + Back * Step + FVector(0.0, 0.0, M.StepCm), S.CellCm * 0.75);
				if (Floor == INDEX_NONE || S.Floors[Floor].Platform != Pair.Key.Key)
				{
					break;
				}
				const FArc Run = Leap(World, M, S.Floors[Floor].At, To, Params);
				if (Run.bOk || Run.Problem == TEXT("blocked"))
				{
					Found = Run;
				}
				else
				{
					break;
				}
			}
			if (Found.bOk)
			{
				break;
			}
		}
		if (Found.bOk)
		{
			Graph.Out[Pair.Key.Key].Add(Graph.Edges.Add(Found));
			Graph.Ends.Add(Pair.Key);
			Graph.Nearest.Remove(Pair.Key);
		}
		else
		{
			Graph.Nearest.Add(Pair.Key, First);
		}
	}
	return Graph;
}

TArray<int32> Reach(const FGraph& Graph, int32 Platforms, int32 Start, TArray<int32>& Via)
{
	TArray<int32> Hops;
	Hops.Init(-1, Platforms);
	Via.Init(INDEX_NONE, Platforms);
	if (!Hops.IsValidIndex(Start))
	{
		return Hops;
	}
	TArray<int32> Queue = {Start};
	Hops[Start] = 0;
	for (int32 Head = 0; Head < Queue.Num(); ++Head)
	{
		for (const int32 Edge : Graph.Out[Queue[Head]])
		{
			const int32 Next = Graph.Ends[Edge].Value;
			if (Hops[Next] < 0)
			{
				Hops[Next] = Hops[Queue[Head]] + 1;
				Via[Next] = Edge;
				Queue.Add(Next);
			}
		}
	}
	return Hops;
}

TSharedPtr<FJsonObject> ArcJson(const FArc& Arc)
{
	const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("kind"), Arc.bJump ? TEXT("jump") : TEXT("drop"));
	Row->SetObjectField(TEXT("from"), McpFlowFieldNav::Spot(Arc.From));
	Row->SetObjectField(TEXT("to"), McpFlowFieldNav::Spot(Arc.To));
	if (!Arc.Problem.IsEmpty())
	{
		Row->SetStringField(TEXT("problem"), Arc.Problem);
		if (Arc.Problem == TEXT("blocked"))
		{
			Row->SetObjectField(TEXT("hit"), McpFlowFieldNav::Spot(Arc.Hit));
		}
		else
		{
			Row->SetNumberField(TEXT("shortCm"), FMath::RoundToDouble(Arc.ShortCm));
		}
	}
	if (Arc.Seconds > 0.0)
	{
		Row->SetObjectField(TEXT("velocity"), McpFlowFieldNav::Spot(Arc.Velocity));
		Row->SetNumberField(TEXT("seconds"), FMath::RoundToDouble(Arc.Seconds * 1000.0) / 1000.0);
		Row->SetNumberField(TEXT("effort"), FMath::RoundToDouble(Arc.Effort * 1000.0) / 1000.0);
	}
	return Row;
}

TSharedPtr<FJsonObject> Explain(const FSurvey& Survey, const FGraph& Graph, const TArray<int32>& Hops, int32 To)
{
	const FArc* Best = nullptr;
	int32 BestFrom = INDEX_NONE;
	for (int32 From = 0; From < Hops.Num(); ++From)
	{
		const FArc* Each = Hops[From] >= 0 ? Graph.Nearest.Find(TPair<int32, int32>(From, To)) : nullptr;
		if (Each && (!Best || Worse(*Best, *Each)))
		{
			Best = Each;
			BestFrom = From;
		}
	}
	const TSharedPtr<FJsonObject> Why = Best ? ArcJson(*Best) : MakeShared<FJsonObject>();
	Why->SetStringField(TEXT("platform"), Survey.Platforms[To].Name());
	Why->SetObjectField(TEXT("at"), McpFlowFieldNav::Spot(Survey.Platforms[To].Box.GetCenter()));
	if (Best)
	{
		Why->SetStringField(TEXT("closestFrom"), Survey.Platforms[BestFrom].Name());
	}
	else
	{
		Why->SetStringField(TEXT("problem"), TEXT("out_of_reach"));
	}
	return Why;
}
} // namespace McpTraversal
