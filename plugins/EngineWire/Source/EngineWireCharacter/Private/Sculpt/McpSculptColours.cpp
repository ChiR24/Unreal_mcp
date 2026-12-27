// Copyright (c) 2025 EngineWire Contributors
// The material each triangle of a sculpt takes. Where two meet the triangles are cut along the line, so that a cheek or a pupil
// has a round edge: given whole to one or the other, they left it saw-toothed.

#include "Sculpt/McpSculptRequest.h"

#include "Async/ParallelFor.h"
#include "HAL/PlatformAtomics.h"
#include "McpCharLoops.h"

namespace McpSculpt
{
namespace
{
struct FColour
{
	int32 Slot = 0;
	int32 Paint = INDEX_NONE; // the paint stroke it comes from
};

struct FColours
{
	const McpSpatial::FMesh* Source = nullptr;
	TArrayView<const FStrokeSpec> Strokes;
	McpSpatial::FWindingNumber Tree;

	FColour At(const FVector3d& P) const
	{
		FColour Out;
		double Best = TNumericLimits<double>::Max();
		if (!Tree.IsEmpty())
		{
			int32 Tri = INDEX_NONE;
			FVector3d Bary;
			Best = Tree.NearestDistance(P, Tri, Bary);
			if (Tri != INDEX_NONE && Source->TriGroups.IsValidIndex(Tri)) Out.Slot = Source->TriGroups[Tri];
		}
		for (const FStrokeSpec& S : Strokes)
		{
			if (S.Material < 0 || S.Stroke.Op != FStroke::EOp::Add) continue;
			const double D = FMath::Abs(S.Stroke.Distance(P));
			if (D < Best)
			{
				Best = D;
				Out.Slot = S.Material;
			}
		}
		for (int32 S = 0; S < Strokes.Num(); ++S)
		{
			if (Strokes[S].Stroke.Op == FStroke::EOp::Paint && Strokes[S].Stroke.Distance(P) <= 0.0) Out = {Strokes[S].Material, S};
		}
		return Out;
	}

	/** Where between A, of slot Slot, and B it changes. Kept off both ends: a cut right beside a corner leaves a sliver. */
	FVector3d Change(const FVector3d& A, const FVector3d& B, int32 Slot) const
	{
		double Low = 0.0, High = 1.0;
		for (int32 I = 0; I < 12; ++I)
		{
			const double Middle = 0.5 * (Low + High);
			(At(A + (B - A) * Middle).Slot == Slot ? Low : High) = Middle;
		}
		return A + (B - A) * FMath::Clamp(High, 0.05, 0.95);
	}
};
} // namespace

void AssignGroups(McpSpatial::FMesh& Mesh, const McpSpatial::FMesh* Source, TArrayView<const FStrokeSpec> Strokes, TArray<int32>& OutPainted, TArray<int32>& OutReached,
	const std::atomic<bool>* Stop)
{
	const auto Stopped = [Stop] { return Stop && Stop->load(std::memory_order_relaxed); };
	FColours Colours;
	Colours.Source = Source;
	Colours.Strokes = Strokes;
	if (Source && Source->NumTriangles() > 0) Colours.Tree.Build(Source->Positions, Source->Indices, 2.0, 2, Stop);
	TArray<FColour> Corner;
	Corner.SetNum(Mesh.Positions.Num());
	ParallelFor(Corner.Num(), [&](int32 V) { if (!Stopped()) Corner[V] = Colours.At(Mesh.Positions[V]); }, McpCharLoops::Flags());
	const TArray<int32> Whole = MoveTemp(Mesh.Indices);
	// One whose corners agree takes what is at its middle: a dot smaller than a triangle is not lost.
	TArray<FColour> Middle;
	Middle.SetNum(Whole.Num() / 3);
	ParallelFor(Middle.Num(), [&](int32 T)
	{
		const int32 A = Whole[T * 3], B = Whole[T * 3 + 1], C = Whole[T * 3 + 2];
		if (!Stopped() && Corner[A].Slot == Corner[B].Slot && Corner[B].Slot == Corner[C].Slot) Middle[T] = Colours.At((Mesh.Positions[A] + Mesh.Positions[B] + Mesh.Positions[C]) / 3.0);
	}, McpCharLoops::Flags());

	Mesh.Indices.Reset(Whole.Num());
	Mesh.TriGroups.Reset(Whole.Num() / 3);
	TArray<int32> PaintedBy;
	PaintedBy.Reserve(Whole.Num() / 3);
	const auto Add = [&](int32 A, int32 B, int32 C, const FColour& Colour)
	{
		Mesh.Indices.Append({A, B, C});
		Mesh.TriGroups.Add(Colour.Slot);
		PaintedBy.Add(Colour.Paint);
	};
	TMap<TPair<int32, int32>, int32> Cuts; // the two triangles of an edge share the vertex it is cut at
	const auto Cut = [&](int32 A, int32 B)
	{
		if (A > B) Swap(A, B);
		int32& At = Cuts.FindOrAdd(TPair<int32, int32>(A, B), INDEX_NONE);
		if (At == INDEX_NONE) At = Mesh.Positions.Add(FVector3d(Colours.Change(Mesh.Positions[A], Mesh.Positions[B], Corner[A].Slot)));
		return At;
	};
	for (int32 T = 0; T + 2 < Whole.Num(); T += 3)
	{
		if ((T & 0xFFFF) == 0 && Stopped()) break;
		// Turned so that B and C are of one slot, where any two are.
		int32 A = Whole[T], B = Whole[T + 1], C = Whole[T + 2];
		for (int32 Turn = 0; Turn < 2 && Corner[B].Slot != Corner[C].Slot; ++Turn)
		{
			const int32 First = A;
			A = B, B = C, C = First;
		}
		const FColour InA = Corner[A], InB = Corner[B], InC = Corner[C];
		if (InA.Slot == InB.Slot && InB.Slot == InC.Slot)
		{
			Add(A, B, C, Middle[T / 3]);
			continue;
		}
		const int32 AB = Cut(A, B), CA = Cut(C, A);
		if (InB.Slot == InC.Slot)
		{
			Add(A, AB, CA, InA);
			Add(AB, B, C, InB);
			Add(AB, C, CA, InB);
			continue;
		}
		const int32 BC = Cut(B, C);
		const int32 All = Mesh.Positions.Add(FVector3d((Mesh.Positions[AB] + Mesh.Positions[BC] + Mesh.Positions[CA]) / 3.0));
		Add(A, AB, All, InA), Add(A, All, CA, InA);
		Add(B, BC, All, InB), Add(B, All, AB, InB);
		Add(C, CA, All, InC), Add(C, All, BC, InC);
	}
	// OutReached: the triangles inside each paint stroke; OutPainted: those it still holds once the later strokes are on.
	OutReached.Init(0, Strokes.Num());
	OutPainted.Init(0, Strokes.Num());
	for (const int32 S : PaintedBy)
	{
		if (S != INDEX_NONE) ++OutPainted[S];
	}
	ParallelFor(Mesh.NumTriangles(), [&](int32 T)
	{
		if (Stopped()) return;
		const FVector3d C = (Mesh.Positions[Mesh.Indices[T * 3]] + Mesh.Positions[Mesh.Indices[T * 3 + 1]] + Mesh.Positions[Mesh.Indices[T * 3 + 2]]) / 3.0;
		for (int32 S = 0; S < Strokes.Num(); ++S)
		{
			if (Strokes[S].Stroke.Op == FStroke::EOp::Paint && Strokes[S].Stroke.Distance(C) <= 0.0) FPlatformAtomics::InterlockedIncrement(&OutReached[S]);
		}
	}, McpCharLoops::Flags());
}
} // namespace McpSculpt
