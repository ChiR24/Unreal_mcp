// Copyright (c) 2025 EngineWire Contributors
// Glass optics: the glass's surface as closed solids, each shell wound to face out of the solid (McpGlassOptics.h,
// CloseShells). The divergence theorem gives a surface's volume only when it is closed and wound one way: an open quad's
// sum depends on where it stands, and a mirrored shell's cancels another's.
#include "Domains/Glass/McpGlassOptics.h"

namespace McpGlassOptics {
namespace GlassShells {
int32 Root(TArray<int32> &Parent, int32 I) {
  while (Parent[I] != I) {
    Parent[I] = Parent[Parent[I]];
    I = Parent[I];
  }
  return I;
}

// The volume the triangles enclose, measured from O (any point: the surface is closed): positive when wound outward.
double SignedVolume(const FTriangles &T, const TArray<int32> &Tris, const FVector3d &O) {
  double V = 0;
  for (const int32 I : Tris) {
    V += FVector3d::DotProduct(T.A[I] - O, FVector3d::CrossProduct(T.B[I] - O, T.C[I] - O)) / 6;
  }
  return V;
}

// Whether P lies inside the closed shell Tris: a ray from it crosses the shell an odd number of times. The direction is
// one no mesh's edges or faces line up with.
bool Inside(const FTriangles &T, const TArray<int32> &Tris, const FVector3d &P) {
  const FVector3d D = FVector3d(0.5772156649, 0.6180339887, 0.5321347).GetSafeNormal();
  int32 Crossings = 0;
  for (const int32 I : Tris) {
    Crossings += RayTriangle(T, I, P, D) > 0 ? 1 : 0;
  }
  return Crossings % 2 == 1;
}
} // namespace GlassShells

bool CloseShells(FTriangles &T, int32 First, int32 Count, double &OutVolume, FString &OutWhy) {
  using namespace GlassShells;
  OutVolume = 0;
  // Corners: positions within Tol of one another (a hundred-thousandth of the surface's size) are one corner, as a mesh's
  // copies of one position may differ in their last bits; found through a grid of Tol cells and their neighbours.
  FBox3d Bounds(ForceInit);
  for (int32 I = First; I < First + Count; ++I) {
    Bounds += T.A[I];
    Bounds += T.B[I];
    Bounds += T.C[I];
  }
  const double Tol = 1e-5 * (1 + Bounds.GetExtent().GetMax());
  TMultiMap<FIntVector, int32> Cells;
  TArray<FVector3d> Corners;
  const auto Corner = [&](const FVector3d &P) {
    const FVector3d G = (P - Bounds.Min) / Tol;
    const FIntVector Cell(FMath::FloorToInt32(G.X), FMath::FloorToInt32(G.Y), FMath::FloorToInt32(G.Z));
    TArray<int32, TInlineAllocator<4>> Near;
    for (int32 N = 0; N < 27; ++N) {
      Near.Reset();
      Cells.MultiFind(Cell + FIntVector(N % 3 - 1, N / 3 % 3 - 1, N / 9 - 1), Near);
      for (const int32 C : Near) {
        if (FVector3d::DistSquared(Corners[C], P) <= Tol * Tol) {
          return C;
        }
      }
    }
    Cells.Add(Cell, Corners.Num());
    return Corners.Add(P);
  };
  TArray<FIntVector> Tri; // each triangle's three corners
  Tri.Reserve(Count);
  for (int32 I = First; I < First + Count; ++I) {
    Tri.Add(FIntVector(Corner(T.A[I]), Corner(T.B[I]), Corner(T.C[I])));
  }
  // Each edge: how often a face meets it, and the balance of the ways it is met (+1 from the lower corner, -1 back). A
  // closed surface meets every edge an even number of times; wound one way, as often each way.
  TMap<TPair<int32, int32>, TPair<int32, int32>> Edges;
  for (const FIntVector &C : Tri) {
    for (int32 K = 0; K < 3; ++K) {
      const int32 From = C[K], To = C[(K + 1) % 3];
      if (From != To) { // a corner folded onto another makes no edge
        TPair<int32, int32> &E = Edges.FindOrAdd(TPair<int32, int32>(FMath::Min(From, To), FMath::Max(From, To)), TPair<int32, int32>(0, 0));
        ++E.Key;
        E.Value += From < To ? 1 : -1;
      }
    }
  }
  int32 Open = 0, Twisted = 0;
  for (const TPair<TPair<int32, int32>, TPair<int32, int32>> &E : Edges) {
    Open += E.Value.Key % 2 == 1 ? 1 : 0;
    Twisted += E.Value.Key % 2 == 0 && E.Value.Value != 0 ? 1 : 0;
  }
  if (Open > 0 || Twisted > 0) {
    OutWhy = Open > 0 ? FString::Printf(TEXT("is open: %d edge(s) border a single face"), Open)
                      : FString::Printf(TEXT("is not wound one way: %d edge(s) are met twice the same way"), Twisted);
    return false;
  }
  // The shells: triangles joined through their corners.
  TArray<int32> Parent;
  Parent.SetNumUninitialized(Corners.Num());
  for (int32 I = 0; I < Parent.Num(); ++I) {
    Parent[I] = I;
  }
  for (const FIntVector &C : Tri) {
    Parent[Root(Parent, C.Y)] = Root(Parent, C.X);
    Parent[Root(Parent, C.Z)] = Root(Parent, C.X);
  }
  TMap<int32, TArray<int32>> ByRoot;
  for (int32 J = 0; J < Tri.Num(); ++J) {
    ByRoot.FindOrAdd(Root(Parent, Tri[J].X)).Add(First + J);
  }
  TArray<TArray<int32>> Shells;
  ByRoot.GenerateValueArray(Shells);
  for (int32 S = 0; S < Shells.Num(); ++S) {
    const TArray<int32> &Shell = Shells[S];
    const double V = SignedVolume(T, Shell, T.A[Shell[0]]);
    // Inside an odd number of the other shells, it bounds a cavity: wound into the cavity, its volume taken out.
    const FVector3d P = (T.A[Shell[0]] + T.B[Shell[0]] + T.C[Shell[0]]) / 3;
    int32 Around = 0;
    for (int32 Other = 0; Other < Shells.Num(); ++Other) {
      Around += Other != S && Inside(T, Shells[Other], P) ? 1 : 0;
    }
    const bool bCavity = Around % 2 == 1;
    if ((V < 0) != bCavity) {
      for (const int32 I : Shell) {
        Swap(T.B[I], T.C[I]);
      }
    }
    OutVolume += bCavity ? -FMath::Abs(V) : FMath::Abs(V);
  }
  return true;
}
} // namespace McpGlassOptics
