// Copyright (c) 2025 EngineWire Contributors

#include "Structure/McpSupportGraph.h"

namespace McpSupportGraph
{
FSupport Analyse(const FGraph& Graph)
{
	FSupport Out;
	const int32 Num = Graph.Mass.Num();
	const int32 Ground = Num;  // the virtual node every anchored piece rests on
	TArray<TArray<int32>> Adjacent;
	Adjacent.SetNum(Num + 1);
	for (const TPair<int32, int32>& Contact : Graph.Contacts)
	{
		if (Contact.Key != Contact.Value && Graph.Mass.IsValidIndex(Contact.Key) && Graph.Mass.IsValidIndex(Contact.Value))
		{
			Adjacent[Contact.Key].AddUnique(Contact.Value);
			Adjacent[Contact.Value].AddUnique(Contact.Key);
		}
	}
	for (int32 Piece = 0; Piece < Num; ++Piece)
	{
		if (Graph.Anchored.IsValidIndex(Piece) && Graph.Anchored[Piece])
		{
			Adjacent[Piece].Add(Ground);
			Adjacent[Ground].Add(Piece);
		}
	}
	// Groups of touching pieces, ignoring the ground.
	{
		TArray<int32> Group;
		Group.Init(INDEX_NONE, Num);
		TArray<int32> Stack;
		for (int32 Seed = 0; Seed < Num; ++Seed)
		{
			if (Group[Seed] != INDEX_NONE)
			{
				continue;
			}
			Group[Seed] = Out.Components;
			Stack.Add(Seed);
			while (Stack.Num())
			{
				const int32 At = Stack.Pop();
				for (const int32 To : Adjacent[At])
				{
					if (To != Ground && Group[To] == INDEX_NONE)
					{
						Group[To] = Out.Components;
						Stack.Add(To);
					}
				}
			}
			++Out.Components;
		}
	}
	// One DFS from the ground: discovery order, low links, subtree masses; a child whose low link does not climb above
	// its parent hangs from that parent alone.
	TArray<int32> Disc, Low, Parent, NextEdge;
	TArray<double> SubMass;
	TArray<int32> SubCount;
	Disc.Init(INDEX_NONE, Num + 1);
	Low.Init(0, Num + 1);
	Parent.Init(INDEX_NONE, Num + 1);
	NextEdge.Init(0, Num + 1);
	SubMass.Init(0.0, Num + 1);
	SubCount.Init(0, Num + 1);
	TArray<double> Held;
	TArray<int32> HeldCount;
	Held.Init(0.0, Num);
	HeldCount.Init(0, Num);
	int32 Time = 0;
	TArray<int32> Stack;
	Disc[Ground] = Low[Ground] = Time++;
	Stack.Add(Ground);
	while (Stack.Num())
	{
		const int32 At = Stack.Last();
		if (NextEdge[At] < Adjacent[At].Num())
		{
			const int32 To = Adjacent[At][NextEdge[At]++];
			if (Disc[To] == INDEX_NONE)
			{
				Parent[To] = At;
				Disc[To] = Low[To] = Time++;
				SubMass[To] = Graph.Mass[To];
				SubCount[To] = 1;
				Stack.Add(To);
			}
			else if (To != Parent[At])
			{
				Low[At] = FMath::Min(Low[At], Disc[To]);
			}
			continue;
		}
		Stack.Pop();
		const int32 Up = Parent[At];
		if (Up == INDEX_NONE)
		{
			continue;
		}
		Low[Up] = FMath::Min(Low[Up], Low[At]);
		SubMass[Up] += SubMass[At];
		SubCount[Up] += SubCount[At];
		if (Up != Ground && Low[At] >= Disc[Up])
		{
			Held[Up] += SubMass[At];
			HeldCount[Up] += SubCount[At];
		}
	}
	for (int32 Piece = 0; Piece < Num; ++Piece)
	{
		if (Disc[Piece] == INDEX_NONE)
		{
			Out.Unsupported.Add(Piece);
			Out.UnsupportedMass += Graph.Mass[Piece];
		}
		else if (HeldCount[Piece] > 0)
		{
			Out.Bearing.Add({Piece, Held[Piece], HeldCount[Piece]});
		}
	}
	Out.Bearing.Sort([](const FBearing& A, const FBearing& B) { return A.HeldMass > B.HeldMass; });
	return Out;
}
} // namespace McpSupportGraph
