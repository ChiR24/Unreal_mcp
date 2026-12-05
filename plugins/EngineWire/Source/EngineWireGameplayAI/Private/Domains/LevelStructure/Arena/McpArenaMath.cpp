// Copyright (c) 2025 EngineWire Contributors
// The arena's grid and graph arithmetic: an exact distance transform and the surfaces with no way back.
#include "Domains/LevelStructure/Arena/McpArena.h"

namespace McpArena {
namespace {
// The squared distance transform of one line (Felzenszwalb and Huttenlocher 2012): F holds 0 at a background sample
// and a large value elsewhere; out, each sample's squared distance to the nearest background sample.
void Line(TArray<double> &F) {
  const int32 N = F.Num();
  TArray<double> D, Z;
  TArray<int32> V;
  D.SetNum(N);
  V.SetNum(N);
  Z.SetNum(N + 1);
  int32 K = 0;
  V[0] = 0;
  Z[0] = -DBL_MAX;
  Z[1] = DBL_MAX;
  for (int32 Q = 1; Q < N; ++Q) {
    double S = ((F[Q] + Q * Q) - (F[V[K]] + V[K] * V[K])) / (2.0 * Q - 2.0 * V[K]);
    while (S <= Z[K]) {
      --K;
      S = ((F[Q] + Q * Q) - (F[V[K]] + V[K] * V[K])) / (2.0 * Q - 2.0 * V[K]);
    }
    ++K;
    V[K] = Q;
    Z[K] = S;
    Z[K + 1] = DBL_MAX;
  }
  K = 0;
  for (int32 Q = 0; Q < N; ++Q) {
    while (Z[K + 1] < Q) {
      ++K;
    }
    D[Q] = (Q - V[K]) * (Q - V[K]) + F[V[K]];
  }
  F = MoveTemp(D);
}
} // namespace

TArray<double> Clearance(const TArray<bool> &Floor, int32 Nx, int32 Ny) {
  // A ring of background round the grid: past its edge is not floor.
  const int32 W = Nx + 2, H = Ny + 2;
  const double Far = 1e20;
  TArray<double> G;
  G.Init(0.0, W * H);
  for (int32 Y = 0; Y < Ny; ++Y) {
    for (int32 X = 0; X < Nx; ++X) {
      G[(Y + 1) * W + X + 1] = Floor[Y * Nx + X] ? Far : 0.0;
    }
  }
  TArray<double> Row;
  for (int32 X = 0; X < W; ++X) {
    Row.SetNum(H);
    for (int32 Y = 0; Y < H; ++Y) {
      Row[Y] = G[Y * W + X];
    }
    Line(Row);
    for (int32 Y = 0; Y < H; ++Y) {
      G[Y * W + X] = Row[Y];
    }
  }
  for (int32 Y = 0; Y < H; ++Y) {
    Row = TArray<double>(&G[Y * W], W);
    Line(Row);
    FMemory::Memcpy(&G[Y * W], Row.GetData(), W * sizeof(double));
  }
  TArray<double> Out;
  Out.SetNum(Nx * Ny);
  for (int32 Y = 0; Y < Ny; ++Y) {
    for (int32 X = 0; X < Nx; ++X) {
      Out[Y * Nx + X] = FMath::Sqrt(G[(Y + 1) * W + X + 1]);
    }
  }
  return Out;
}

namespace {
// The groups reachable from From, each step's next groups given by Next.
TArray<bool> Spread(int32 N, int32 From, TFunctionRef<void(int32, TArray<int32> &)> Next) {
  TArray<bool> Seen;
  Seen.Init(false, N);
  TArray<int32> Queue = {From};
  Seen[From] = true;
  TArray<int32> Step;
  for (int32 Head = 0; Head < Queue.Num(); ++Head) {
    Step.Reset();
    Next(Queue[Head], Step);
    for (const int32 To : Step) {
      if (!Seen[To]) {
        Seen[To] = true;
        Queue.Add(To);
      }
    }
  }
  return Seen;
}
} // namespace

TArray<bool> ComesBack(const TArray<TArray<int32>> &Edges, int32 Main) {
  const int32 N = Edges.Num();
  if (!Edges.IsValidIndex(Main)) {
    TArray<bool> None;
    None.Init(false, N);
    return None;
  }
  return Spread(N, Main, [&Edges, N](int32 G, TArray<int32> &Out) {
    for (int32 From = 0; From < N; ++From) {
      if (Edges[From].Contains(G)) {
        Out.Add(From);
      }
    }
  });
}

TArray<int32> Trapped(const TArray<TArray<int32>> &Edges, int32 Main) {
  if (!Edges.IsValidIndex(Main)) {
    return {};
  }
  const TArray<bool> Ahead = Spread(Edges.Num(), Main, [&Edges](int32 G, TArray<int32> &Out) { Out = Edges[G]; });
  const TArray<bool> Back = ComesBack(Edges, Main);
  TArray<int32> Out;
  for (int32 G = 0; G < Edges.Num(); ++G) {
    if (Ahead[G] && !Back[G]) {
      Out.Add(G);
    }
  }
  return Out;
}
} // namespace McpArena
