// Copyright (c) 2025 EngineWire Contributors

#include "Crowd/McpCrowdNet.h"

namespace McpCrowdNet
{
int32 FNet::MaxFlow(int32 Source, int32 Sink)
{
	int32 Flow = 0;
	TArray<int32> Level, Next;
	while (true)
	{
		Level.Init(-1, Out.Num());
		TArray<int32> Queue = {Source};
		Level[Source] = 0;
		for (int32 Head = 0; Head < Queue.Num(); ++Head)
		{
			for (const int32 E : Out[Queue[Head]])
			{
				if (Edges[E].Cap > 0 && Level[Edges[E].To] < 0)
				{
					Level[Edges[E].To] = Level[Queue[Head]] + 1;
					Queue.Add(Edges[E].To);
				}
			}
		}
		if (Level[Sink] < 0)
		{
			return Flow;
		}
		Next.Init(0, Out.Num());
		// Iterative blocking flow: unit capacities on every path through an agent, so each push carries 1.
		while (true)
		{
			TArray<int32> Path;  // edges
			int32 Node = Source;
			while (Node != Sink)
			{
				bool bAdvanced = false;
				for (; Next[Node] < Out[Node].Num(); ++Next[Node])
				{
					const int32 E = Out[Node][Next[Node]];
					if (Edges[E].Cap > 0 && Level[Edges[E].To] == Level[Node] + 1)
					{
						Path.Add(E);
						Node = Edges[E].To;
						bAdvanced = true;
						break;
					}
				}
				if (!bAdvanced)
				{
					if (Node == Source)
					{
						break;
					}
					Level[Node] = -1;  // dead end
					const int32 Back = Path.Pop();
					Node = Edges[Back ^ 1].To;
					++Next[Node];
				}
			}
			if (Node != Sink)
			{
				break;
			}
			int32 Push = TNumericLimits<int32>::Max();
			for (const int32 E : Path)
			{
				Push = FMath::Min(Push, Edges[E].Cap);
			}
			for (const int32 E : Path)
			{
				Edges[E].Cap -= Push;
				Edges[E ^ 1].Cap += Push;
			}
			Flow += Push;
		}
	}
}

double FNet::MinCostFlow(int32 Source, int32 Sink, int32 Want, int32& Got)
{
	const int32 N = Out.Num();
	TArray<double> Potential, Dist;
	TArray<int32> Via;
	Potential.Init(0.0, N);
	double Cost = 0.0;
	Got = 0;
	while (Got < Want)
	{
		Dist.Init(Never, N);
		Via.Init(INDEX_NONE, N);
		Dist[Source] = 0.0;
		TArray<TPair<double, int32>> Heap;
		Heap.HeapPush({0.0, Source}, [](const TPair<double, int32>& A, const TPair<double, int32>& B) { return A.Key < B.Key; });
		while (Heap.Num())
		{
			TPair<double, int32> Top;
			Heap.HeapPop(Top, [](const TPair<double, int32>& A, const TPair<double, int32>& B) { return A.Key < B.Key; });
			if (Top.Key > Dist[Top.Value])
			{
				continue;
			}
			for (const int32 E : Out[Top.Value])
			{
				const FEdge& Edge = Edges[E];
				if (Edge.Cap <= 0)
				{
					continue;
				}
				const double Reduced = Edge.Cost + Potential[Top.Value] - Potential[Edge.To];
				const double Candidate = Top.Key + FMath::Max(0.0, Reduced);
				if (Candidate < Dist[Edge.To] - 1e-12)
				{
					Dist[Edge.To] = Candidate;
					Via[Edge.To] = E;
					Heap.HeapPush({Candidate, Edge.To}, [](const TPair<double, int32>& A, const TPair<double, int32>& B) { return A.Key < B.Key; });
				}
			}
		}
		if (Dist[Sink] == Never)
		{
			break;
		}
		for (int32 Node = 0; Node < N; ++Node)
		{
			if (Dist[Node] < Never)
			{
				Potential[Node] += Dist[Node];
			}
		}
		int32 Push = Want - Got;
		for (int32 Node = Sink; Node != Source; Node = Edges[Via[Node] ^ 1].To)
		{
			Push = FMath::Min(Push, Edges[Via[Node]].Cap);
		}
		for (int32 Node = Sink; Node != Source; Node = Edges[Via[Node] ^ 1].To)
		{
			Edges[Via[Node]].Cap -= Push;
			Edges[Via[Node] ^ 1].Cap += Push;
			Cost += Push * Edges[Via[Node]].Cost;
		}
		Got += Push;
	}
	return Cost;
}
} // namespace McpCrowdNet
