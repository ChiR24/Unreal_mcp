// Copyright (c) 2025 EngineWire Contributors
// Glass optics: the k-nearest-neighbour photon density (Loftsgaarden and Quesenberry 1965) read from a summed-area
// table of counts and weights (McpGlassOptics.h).
#include "Domains/Glass/McpGlassOptics.h"

namespace McpGlassOptics {
TArray<double> KnnDensity(const TArray<double> &Weights, const TArray<int32> &Counts, int32 W, int32 H, double TexelCm, int32 K) {
  TArray<double> Out;
  Out.SetNumZeroed(W * H);
  if (W <= 0 || H <= 0 || Weights.Num() != W * H || Counts.Num() != W * H) {
    return Out;
  }
  // Summed-area tables (one row and column of zeros in front) make every square's sum four reads.
  const int32 SW = W + 1;
  TArray<double> SumW, SumC;
  SumW.SetNumZeroed(SW * (H + 1));
  SumC.SetNumZeroed(SW * (H + 1));
  for (int32 Y = 0; Y < H; ++Y) {
    for (int32 X = 0; X < W; ++X) {
      const int32 I = (Y + 1) * SW + X + 1;
      SumW[I] = Weights[Y * W + X] + SumW[I - 1] + SumW[I - SW] - SumW[I - SW - 1];
      SumC[I] = Counts[Y * W + X] + SumC[I - 1] + SumC[I - SW] - SumC[I - SW - 1];
    }
  }
  auto Box = [&](const TArray<double> &S, int32 X0, int32 Y0, int32 X1, int32 Y1) { return S[Y1 * SW + X1] - S[Y0 * SW + X1] - S[Y1 * SW + X0] + S[Y0 * SW + X0]; };
  const int32 Largest = FMath::Max(W, H);
  for (int32 Y = 0; Y < H; ++Y) {
    for (int32 X = 0; X < W; ++X) {
      // Squares of side 1, 3, 5, 9, ... grown until they hold K photons: the k-NN radius in the Chebyshev metric, so each
      // estimate is K photons' flux over the area that holds them. Clipped at the grid's edge, the area is what lies
      // inside. The last square reaches every texel from any texel (half-side Largest - 1): where even it holds fewer than
      // K photons, the whole grid does, and the estimate stays zero.
      for (int32 Step = 0;; Step = Step ? Step * 2 : 1) {
        const int32 R = FMath::Min(Step, Largest - 1);
        const int32 X0 = FMath::Max(0, X - R), Y0 = FMath::Max(0, Y - R), X1 = FMath::Min(W, X + R + 1), Y1 = FMath::Min(H, Y + R + 1);
        if (Box(SumC, X0, Y0, X1, Y1) >= K) {
          Out[Y * W + X] = Box(SumW, X0, Y0, X1, Y1) / (double(X1 - X0) * (Y1 - Y0) * TexelCm * TexelCm);
          break;
        }
        if (R == Largest - 1) {
          break;
        }
      }
    }
  }
  return Out;
}
} // namespace McpGlassOptics
