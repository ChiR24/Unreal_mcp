// Copyright (c) 2025 EngineWire Contributors
// Glass optics: the triangle BVH (binned SAH) and the k-nearest-neighbour density pyramid (McpGlassOptics.h).
#include "Domains/Glass/McpGlassOptics.h"

namespace McpGlassOptics {
namespace {
constexpr int32 Bins = 12;
constexpr int32 LeafSize = 4;
constexpr int32 MaxDepth = 40;

double Area(const FBox3d &B) {
  if (!B.IsValid) {
    return 0;
  }
  const FVector3d E = B.Max - B.Min;
  return 2 * (E.X * E.Y + E.Y * E.Z + E.Z * E.X);
}

FBox3d TriBox(const FTriangles &T, int32 I) {
  FBox3d B(ForceInit);
  B += T.A[I];
  B += T.B[I];
  B += T.C[I];
  return B;
}

// The ray as the slab test reads it: per axis the inverse direction, or flat (no motion along that axis at all).
struct FSlabRay {
  FVector3d O, InvD;
  bool bFlat[3];
  FSlabRay(const FVector3d &Origin, const FVector3d &D) : O(Origin) {
    for (int32 A = 0; A < 3; ++A) {
      // Below the smallest normal double the inverse would overflow: such a ray does not move along that axis.
      bFlat[A] = FMath::Abs(D[A]) < TNumericLimits<double>::Min();
      InvD[A] = bFlat[A] ? 0 : 1 / D[A];
    }
  }
};

// Slab test: the entry distance, or a negative on a miss within [0, MaxT]. Along a flat axis the ray stays at its origin,
// so it is in the slab throughout (a ray along the box's face included) or never.
double HitBox(const FBox3d &B, const FSlabRay &R, double MaxT) {
  double T0 = 0, T1 = MaxT;
  for (int32 A = 0; A < 3; ++A) {
    if (R.bFlat[A]) {
      if (R.O[A] < B.Min[A] || R.O[A] > B.Max[A]) {
        return -1;
      }
      continue;
    }
    double Near = (B.Min[A] - R.O[A]) * R.InvD[A], Far = (B.Max[A] - R.O[A]) * R.InvD[A];
    if (Near > Far) {
      Swap(Near, Far);
    }
    T0 = FMath::Max(T0, Near);
    T1 = FMath::Min(T1, Far);
    if (T0 > T1) {
      return -1;
    }
  }
  return T0;
}
} // namespace

double RayTriangle(const FTriangles &T, int32 I, const FVector3d &O, const FVector3d &D) {
  const FVector3d E1 = T.B[I] - T.A[I], E2 = T.C[I] - T.A[I];
  const FVector3d P = FVector3d::CrossProduct(D, E2);
  const double Det = FVector3d::DotProduct(E1, P);
  if (FMath::Abs(Det) < 1e-12) {
    return -1;
  }
  const double Inv = 1 / Det;
  const FVector3d S = O - T.A[I];
  const double U = FVector3d::DotProduct(S, P) * Inv;
  if (U < 0 || U > 1) {
    return -1;
  }
  const FVector3d Q = FVector3d::CrossProduct(S, E1);
  const double V = FVector3d::DotProduct(D, Q) * Inv;
  if (V < 0 || U + V > 1) {
    return -1;
  }
  return FVector3d::DotProduct(E2, Q) * Inv;
}

void FBvh::Build(const FTriangles &InTris) {
  Tris = &InTris;
  Nodes.Reset();
  Order.Reset();
  const int32 N = InTris.A.Num();
  if (N == 0) {
    return;
  }
  TArray<FVector3d> Centroids;
  Centroids.SetNumUninitialized(N);
  for (int32 I = 0; I < N; ++I) {
    Order.Add(I);
    Centroids[I] = (InTris.A[I] + InTris.B[I] + InTris.C[I]) / 3;
  }
  Nodes.Reserve(2 * N);
  BuildNode(0, N, Centroids, 0);
}

int32 FBvh::BuildNode(int32 First, int32 Count, const TArray<FVector3d> &Centroids, int32 Depth) {
  const int32 Index = Nodes.AddDefaulted();
  FBox3d Box(ForceInit), CBox(ForceInit);
  for (int32 I = First; I < First + Count; ++I) {
    Box += TriBox(*Tris, Order[I]);
    CBox += Centroids[Order[I]];
  }
  Nodes[Index].Box = Box;
  Nodes[Index].First = First;
  Nodes[Index].Count = Count;
  if (Count <= LeafSize || Depth >= MaxDepth) {
    return Index;
  }
  // Binned SAH over the three axes: cost of a split = A_l N_l + A_r N_r (traversal constant and the parent's area
  // shared by every split, so left out); a leaf costs A N.
  double Best = Area(Box) * Count;
  int32 BestAxis = -1, BestBin = 0;
  for (int32 Axis = 0; Axis < 3; ++Axis) {
    const double Lo = CBox.Min[Axis], Ext = CBox.Max[Axis] - Lo;
    if (Ext < 1e-9) {
      continue;
    }
    FBox3d BinBox[Bins];
    int32 BinCount[Bins] = {};
    for (FBox3d &B : BinBox) {
      B = FBox3d(ForceInit);
    }
    for (int32 I = First; I < First + Count; ++I) {
      const int32 B = FMath::Clamp(int32((Centroids[Order[I]][Axis] - Lo) / Ext * Bins), 0, Bins - 1);
      ++BinCount[B];
      BinBox[B] += TriBox(*Tris, Order[I]);
    }
    double RightArea[Bins];
    int32 RightCount[Bins];
    FBox3d Acc(ForceInit);
    int32 Cnt = 0;
    for (int32 B = Bins - 1; B > 0; --B) {
      Acc += BinBox[B];
      Cnt += BinCount[B];
      RightArea[B] = Area(Acc);
      RightCount[B] = Cnt;
    }
    Acc = FBox3d(ForceInit);
    Cnt = 0;
    for (int32 B = 0; B < Bins - 1; ++B) {
      Acc += BinBox[B];
      Cnt += BinCount[B];
      if (Cnt == 0 || RightCount[B + 1] == 0) {
        continue;
      }
      const double Cost = Area(Acc) * Cnt + RightArea[B + 1] * RightCount[B + 1];
      if (Cost < Best) {
        Best = Cost;
        BestAxis = Axis;
        BestBin = B;
      }
    }
  }
  if (BestAxis < 0) {
    return Index;
  }
  const double Lo = CBox.Min[BestAxis], Ext = CBox.Max[BestAxis] - Lo;
  int32 Mid = First;
  for (int32 I = First; I < First + Count; ++I) {
    const int32 B = FMath::Clamp(int32((Centroids[Order[I]][BestAxis] - Lo) / Ext * Bins), 0, Bins - 1);
    if (B <= BestBin) {
      Swap(Order[I], Order[Mid++]);
    }
  }
  const int32 Left = BuildNode(First, Mid - First, Centroids, Depth + 1);
  const int32 Right = BuildNode(Mid, First + Count - Mid, Centroids, Depth + 1);
  Nodes[Index].Left = Left;
  Nodes[Index].Right = Right;
  Nodes[Index].Count = 0;
  return Index;
}

bool FBvh::Trace(const FVector3d &O, const FVector3d &D, double MinT, double &OutT, int32 &OutTri, int32 SkipTri) const {
  if (!Nodes.Num()) {
    return false;
  }
  const FSlabRay Ray(O, D);
  double BestT = TNumericLimits<double>::Max();
  int32 BestTri = -1;
  int32 Stack[2 * MaxDepth + 8];
  int32 Sp = 0;
  Stack[Sp++] = 0;
  while (Sp > 0) {
    const FNode &Node = Nodes[Stack[--Sp]];
    if (HitBox(Node.Box, Ray, BestT) < 0) {
      continue;
    }
    if (Node.Left < 0) {
      for (int32 I = Node.First; I < Node.First + Node.Count; ++I) {
        const double T = Order[I] == SkipTri ? -1 : RayTriangle(*Tris, Order[I], O, D);
        if (T > MinT && T < BestT) {
          BestT = T;
          BestTri = Order[I];
        }
      }
    } else {
      Stack[Sp++] = Node.Right;
      Stack[Sp++] = Node.Left;
    }
  }
  if (BestTri < 0) {
    return false;
  }
  OutT = BestT;
  OutTri = BestTri;
  return true;
}

// By default GetSafeNormal calls a face under a tenth of a millimetre across zero: light went through it as if it were not there.
FVector3d FBvh::Normal(int32 Tri) const { return FVector3d::CrossProduct(Tris->B[Tri] - Tris->A[Tri], Tris->C[Tri] - Tris->A[Tri]).GetSafeNormal(1e-30); }
} // namespace McpGlassOptics
