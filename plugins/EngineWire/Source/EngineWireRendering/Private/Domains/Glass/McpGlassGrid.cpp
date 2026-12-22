// Copyright (c) 2025 EngineWire Contributors
// The caustic's grid: the landings kept for the texture binned over a square across the sun and turned into each
// channel's share of the sun by k-nearest-neighbour density (McpGlass.h, DrawGrid).
#include "Domains/Glass/McpGlass.h"

namespace McpGlass {
namespace GlassGrid {
// The landings' flux from its 1st to its 99th percentile along one axis of the plane (U, else V).
void Quantiles(const TArray<FLanding> &Landings, bool bU, double &Lo, double &Hi) {
  TArray<TPair<float, float>> Axis;
  Axis.Reserve(Landings.Num());
  double Total = 0;
  for (const FLanding &P : Landings) {
    Axis.Emplace(bU ? P.U : P.V, P.W);
    Total += P.W;
  }
  Axis.Sort([](const TPair<float, float> &A, const TPair<float, float> &B) { return A.Key < B.Key; });
  double Sum = 0;
  Lo = Axis[0].Key, Hi = Axis.Last().Key;
  bool bLo = false;
  for (const TPair<float, float> &E : Axis) {
    Sum += E.Value;
    if (!bLo && Sum >= 0.01 * Total) {
      Lo = E.Key, bLo = true;
    }
    if (Sum >= 0.99 * Total) {
      Hi = E.Key;
      break;
    }
  }
}
} // namespace GlassGrid

bool DrawGrid(const TArray<FLanding> &Landings, int32 Texels, int32 Neighbours, double FluxOnGlass, FCaustic &Out, FString &OutWhy) {
  if (Landings.Num() == 0 || Texels < 8 || !(FluxOnGlass > 0)) {
    OutWhy = TEXT("no landing to draw the caustic from");
    return false;
  }
  // The grid: square, over the landings' flux from its 1st to its 99th percentile on each axis, two empty texels each
  // side so the light function's clamped edge is dark. What lands beyond (light reflected off the glass, sprayed thin
  // over everything around) is left out of the texture and reported (Outside): one grid cannot resolve a focus a
  // centimetre wide and a glow metres wide at once.
  double A0, A1, B0, B1;
  GlassGrid::Quantiles(Landings, true, A0, A1);
  GlassGrid::Quantiles(Landings, false, B0, B1);
  const int32 N = Out.Texels = Texels;
  const double Span = FMath::Max3(A1 - A0, B1 - B0, 1.0);
  Out.Size = Span * N / (N - 4);
  const double Texel = Out.Size / N;
  Out.U0 = 0.5 * (A0 + A1) - 0.5 * Out.Size, Out.V0 = 0.5 * (B0 + B1) - 0.5 * Out.Size;
  TArray<double> Weights[3];
  TArray<int32> Counts[3];
  for (int32 C = 0; C < 3; ++C) {
    Weights[C].SetNumZeroed(N * N), Counts[C].SetNumZeroed(N * N);
  }
  // The span's two ends fall on the interior's two edges (texel coordinates 2 and N - 2): both belong to the grid, the
  // upper one to the last interior texel. A millionth of a texel absorbs the rounding of the coordinates.
  constexpr double Slack = 1e-6;
  for (const FLanding &P : Landings) {
    const double Fx = (P.U - Out.U0) / Texel, Fy = (P.V - Out.V0) / Texel;
    if (!(Fx >= 2 - Slack && Fy >= 2 - Slack && Fx <= N - 2 + Slack && Fy <= N - 2 + Slack)) {
      Out.Outside[P.C] += P.W / FluxOnGlass;
      continue;
    }
    const int32 I = FMath::Clamp(int32(Fy), 2, N - 3) * N + FMath::Clamp(int32(Fx), 2, N - 3);
    Weights[P.C][I] += P.W;
    ++Counts[P.C][I];
  }
  Out.Share.Init(FLinearColor(0, 0, 0, 0), N * N);
  for (int32 C = 0; C < 3; ++C) {
    TArray<double> E = McpGlassOptics::KnnDensity(Weights[C], Counts[C], N, N, Texel, Neighbours);
    for (int32 Y = 0; Y < N; ++Y) {
      for (int32 X = 0; X < N; ++X) {
        E[Y * N + X] = (X < 2 || Y < 2 || X >= N - 2 || Y >= N - 2) ? 0 : E[Y * N + X];
        Out.Max[C] = FMath::Max(Out.Max[C], E[Y * N + X]);
      }
    }
    for (int32 I = 0; I < N * N; ++I) {
      (&Out.Share[I].R)[C] = Out.Max[C] > 0 ? float(E[I] / Out.Max[C]) : 0.f;
    }
  }
  // A channel with fewer than k photons on the whole grid has no density anywhere; with none in any channel the texture
  // would be black and the lights dark, so nothing is written.
  if (Out.Max.GetMax() <= 0) {
    int32 Most = 0;
    for (int32 C = 0; C < 3; ++C) {
      int32 Sum = 0;
      for (const int32 Count : Counts[C]) {
        Sum += Count;
      }
      Most = FMath::Max(Most, Sum);
    }
    OutWhy = FString::Printf(TEXT("the caustic's grid holds at most %d photons in a channel, fewer than neighbours (%d): raise photons or lower neighbours"), Most,
                             Neighbours);
    return false;
  }
  return true;
}
} // namespace McpGlass
