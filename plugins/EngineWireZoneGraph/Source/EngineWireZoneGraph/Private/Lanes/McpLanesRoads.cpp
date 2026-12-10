// Copyright (c) 2025 EngineWire Contributors
//
// Roads planned into lane shapes: where roads are cut (one ends on another, two cross), the pieces between cuts, and the
// nodes their ends join at, each a straight join, an intersection or a dead end.

#include "Lanes/McpLanes.h"
#include "Lanes/McpPolyline.h"

namespace McpLanes
{
void PlanRoads(const TArray<FRoad>& InRoads, double JoinCm, double TrimCm, FPlan& Out)
{
	using namespace Polyline;
	TArray<FRoad> Roads = InRoads;
	TArray<TArray<double>> D, Cuts;
	for (FRoad& Road : Roads)
	{
		if (Road.bClosed && Road.Points.Num() > 2)
		{
			const FVector First = Road.Points[0];  // an element of the array it grows would dangle once the array moves
			Road.Points.Add(First);
		}
		D.Add(Along(Road.Points));
		Cuts.AddDefaulted();
	}
	const auto Interior = [&](int32 R, double S) { return Roads[R].bClosed || (S > JoinCm && S < D[R].Last() - JoinCm); };
	// One road ending on another's middle cuts that one.
	for (int32 R = 0; R < Roads.Num(); ++R)
	{
		for (int32 Side = 0; Side < 2 && !Roads[R].bClosed && Roads[R].Points.Num() > 1; ++Side)
		{
			const FVector End = Side ? Roads[R].Points.Last() : Roads[R].Points[0];
			for (int32 B = 0; B < Roads.Num(); ++B)
			{
				double S = 0.0;
				if (Roads[B].Points.Num() > 1 && Nearest(Roads[B].Points, D[B], End, S) <= JoinCm && Interior(B, S) && (B != R || FMath::Abs(S - (Side ? D[R].Last() : 0.0)) > 2.0 * JoinCm))
				{
					Cuts[B].Add(S);
				}
			}
		}
	}
	// Two roads crossing (at about one height: not a bridge over the other) cut each other.
	for (int32 R = 0; R < Roads.Num(); ++R)
	{
		for (int32 B = R; B < Roads.Num(); ++B)
		{
			const TArray<FVector>& P = Roads[R].Points;
			const TArray<FVector>& Q = Roads[B].Points;
			for (int32 I = 1; I < P.Num(); ++I)
			{
				for (int32 J = (B == R ? I + 2 : 1); J < Q.Num(); ++J)
				{
					const FVector2D A(P[I - 1]), Ar = FVector2D(P[I]) - A, C(Q[J - 1]), Cs = FVector2D(Q[J]) - C;
					const double Den = Ar ^ Cs;
					const double T = FMath::Abs(Den) > KINDA_SMALL_NUMBER ? ((C - A) ^ Cs) / Den : -1.0;
					const double U = FMath::Abs(Den) > KINDA_SMALL_NUMBER ? ((C - A) ^ Ar) / Den : -1.0;
					if (T < 0.0 || T > 1.0 || U < 0.0 || U > 1.0 || FMath::Abs(FMath::Lerp(P[I - 1].Z, P[I].Z, T) - FMath::Lerp(Q[J - 1].Z, Q[J].Z, U)) > 300.0)
					{
						continue;
					}
					const double SR = D[R][I - 1] + T * (D[R][I] - D[R][I - 1]), SB = D[B][J - 1] + U * (D[B][J] - D[B][J - 1]);
					// A road meeting itself near the same place is its own bend, and a closed road's last segment ends where its
					// first begins: around the loop that is no distance, and it cut a promenade at its seam into a false crossing.
					const double Apart = FMath::Abs(SR - SB);
					const double Gap = Roads[R].bClosed ? FMath::Min(Apart, D[R].Last() - Apart) : Apart;
					if (Interior(R, SR) && Interior(B, SB) && !(B == R && Gap < 2.0 * JoinCm))
					{
						Cuts[R].Add(SR);
						Cuts[B].Add(SB);
					}
				}
			}
		}
	}
	// Pieces between cuts, and their ends.
	TArray<TTuple<int32, bool, FVector>> Ends;
	for (int32 R = 0; R < Roads.Num(); ++R)
	{
		if (Roads[R].Points.Num() < 2)
		{
			continue;
		}
		TArray<double>& C = Cuts[R];
		C.Sort();
		for (int32 I = C.Num() - 1; I > 0; --I)
		{
			if (C[I] - C[I - 1] < 1.0)
			{
				C.RemoveAt(I);
			}
		}
		if (Roads[R].bClosed && C.IsEmpty())
		{
			C = {0.0, D[R].Last() * 0.5};
		}
		TArray<double> Stops = Roads[R].bClosed ? C : TArray<double>{0.0};
		if (!Roads[R].bClosed)
		{
			Stops.Append(C);
			Stops.Add(D[R].Last());
		}
		const int32 Count = Roads[R].bClosed ? Stops.Num() : Stops.Num() - 1;
		for (int32 I = 0; I < Count; ++I)
		{
			FPiece& Piece = Out.Pieces.AddDefaulted_GetRef();
			Piece.Road = R;
			Piece.Points = Slice(Roads[R].Points, D[R], Stops[I], Stops[(I + 1) % Stops.Num()]);
			Ends.Add({Out.Pieces.Num() - 1, false, Piece.Points[0]});
			Ends.Add({Out.Pieces.Num() - 1, true, Piece.Points.Last()});
		}
	}
	// Ends within JoinCm of each other are one node.
	TArray<int32> Parent;
	for (int32 I = 0; I < Ends.Num(); ++I)
	{
		Parent.Add(I);
	}
	const auto Find = [&](int32 X) { while (Parent[X] != X) { X = Parent[X] = Parent[Parent[X]]; } return X; };
	for (int32 I = 0; I < Ends.Num(); ++I)
	{
		for (int32 J = I + 1; J < Ends.Num(); ++J)
		{
			if (FVector::Dist(Ends[I].Get<2>(), Ends[J].Get<2>()) <= JoinCm)
			{
				Parent[Find(I)] = Find(J);
			}
		}
	}
	TMap<int32, int32> NodeOf;
	for (int32 I = 0; I < Ends.Num(); ++I)
	{
		int32& Node = NodeOf.FindOrAdd(Find(I), INDEX_NONE);
		Node = Node == INDEX_NONE ? Out.Nodes.AddDefaulted() : Node;
		Out.Nodes[Node].Ends.Add({Ends[I].Get<0>(), Ends[I].Get<1>()});
		Out.Nodes[Node].At += Ends[I].Get<2>();
		(Ends[I].Get<1>() ? Out.Pieces[Ends[I].Get<0>()].EndNode : Out.Pieces[Ends[I].Get<0>()].StartNode) = Node;
	}
	for (FNode& Node : Out.Nodes)
	{
		Node.At /= Node.Ends.Num();
		if (Node.Ends.Num() < 2)
		{
			continue;
		}
		const TArray<FVector>& A = Out.Pieces[Node.Ends[0].Key].Points;
		const TArray<FVector>& B = Out.Pieces[Node.Ends[1].Key].Points;
		const FVector EndA = Node.Ends[0].Value ? A.Last() : A[0], EndB = Node.Ends[1].Value ? B.Last() : B[0];
		const bool bStraight = Node.Ends.Num() == 2 && FVector::Dist(EndA, EndB) < 1.0
			&& FVector::DotProduct(Inward(A, Node.Ends[0].Value), -Inward(B, Node.Ends[1].Value)) > FMath::Cos(FMath::DegreesToRadians(5.0));
		Node.bJunction = !bStraight;
	}
	for (FNode& Node : Out.Nodes)
	{
		for (const TPair<int32, bool>& End : Node.Ends)
		{
			FPiece& Piece = Out.Pieces[End.Key];
			if (Node.bJunction)
			{
				Trim(Piece.Points, End.Value, Node.At, TrimCm);
				Node.Connectors.Add({End.Value ? Piece.Points.Last() : Piece.Points[0], Inward(Piece.Points, End.Value), End.Value});
			}
		}
		// Round the node, so the shape's points run along its edge.
		Node.Connectors.Sort([&](const FConnector& X, const FConnector& Y)
		{
			return FMath::Atan2(X.At.Y - Node.At.Y, X.At.X - Node.At.X) < FMath::Atan2(Y.At.Y - Node.At.Y, Y.At.X - Node.At.X);
		});
	}
	for (const FPiece& Piece : Out.Pieces)
	{
		double Length = 0.0;
		for (int32 I = 1; I < Piece.Points.Num(); ++I)
		{
			Length += FVector::Dist(Piece.Points[I - 1], Piece.Points[I]);
		}
		if (Length < 100.0)
		{
			Out.TooShort.AddUnique(Roads[Piece.Road].Name);
		}
	}
}
} // namespace McpLanes
