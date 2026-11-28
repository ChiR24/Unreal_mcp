// Copyright (c) 2025 EngineWire Contributors
// The toon look's numbers from the frame: the Lloyd-Max quantiser of the light each pixel receives, and Otsu's threshold
// of each edge term (McpToonLook.h).
#include "Domains/Toon/McpToonLook.h"

#include "Algo/BinarySearch.h"

namespace McpToonLook {
FQuantizer LloydMax(const TArray<float> &Values, int32 Bands, int32 MaxIterations) {
  FQuantizer Q;
  Bands = FMath::Clamp(Bands, 1, MaxBands);
  TArray<float> Sorted = Values;
  Sorted.Sort();
  const int32 N = Sorted.Num();
  if (N == 0) {
    return Q;
  }
  // Prefix sums over the sorted values: each cell's count and mean is two binary searches.
  TArray<double> Prefix, Prefix2;
  Prefix.SetNumUninitialized(N + 1);
  Prefix2.SetNumUninitialized(N + 1);
  Prefix[0] = Prefix2[0] = 0;
  for (int32 I = 0; I < N; ++I) {
    Prefix[I + 1] = Prefix[I] + Sorted[I];
    Prefix2[I + 1] = Prefix2[I] + double(Sorted[I]) * Sorted[I];
  }
  Q.MeanIn = Prefix[N] / N;
  const auto Below = [&](double T) { return int32(Algo::LowerBound(Sorted, float(T))); }; // first index >= T
  // Start at the quantiles, so every cell holds values (the iteration never empties a cell that starts full here, as
  // a level is the mean of its own values and a threshold sits between two such means).
  Q.Levels.SetNum(Bands);
  for (int32 B = 0; B < Bands; ++B) {
    const int32 Lo = int64(N) * B / Bands, Hi = FMath::Max(Lo + 1, int32(int64(N) * (B + 1) / Bands));
    Q.Levels[B] = (Prefix[Hi] - Prefix[Lo]) / (Hi - Lo);
  }
  Q.Thresholds.SetNum(Bands - 1);
  for (Q.Iterations = 0; Q.Iterations < MaxIterations; ++Q.Iterations) {
    for (int32 B = 0; B + 1 < Bands; ++B) {
      Q.Thresholds[B] = 0.5 * (Q.Levels[B] + Q.Levels[B + 1]);
    }
    double Moved = 0;
    for (int32 B = 0; B < Bands; ++B) {
      const int32 Lo = B == 0 ? 0 : Below(Q.Thresholds[B - 1]);
      const int32 Hi = B + 1 == Bands ? N : Below(Q.Thresholds[B]);
      if (Hi > Lo) {
        const double Level = (Prefix[Hi] - Prefix[Lo]) / (Hi - Lo);
        Moved = FMath::Max(Moved, FMath::Abs(Level - Q.Levels[B]));
        Q.Levels[B] = Level;
      }
    }
    if (Moved < 1e-6) {
      break;
    }
  }
  for (int32 B = 0; B + 1 < Bands; ++B) {
    Q.Thresholds[B] = 0.5 * (Q.Levels[B] + Q.Levels[B + 1]);
  }
  // Each cell's share, the squared error (sum of (v - level)^2 = sum v^2 - 2 level sum v + n level^2), the mean out.
  Q.Shares.SetNum(Bands);
  double Error = 0, Out = 0;
  for (int32 B = 0; B < Bands; ++B) {
    const int32 Lo = B == 0 ? 0 : Below(Q.Thresholds[B - 1]);
    const int32 Hi = B + 1 == Bands ? N : Below(Q.Thresholds[B]);
    const double Count = Hi - Lo, Sum = Prefix[Hi] - Prefix[Lo], Sum2 = Prefix2[Hi] - Prefix2[Lo];
    const double L = Q.Levels[B];
    Q.Shares[B] = Count / N;
    Error += Sum2 - 2 * L * Sum + Count * L * L;
    Out += Count * L;
  }
  Q.Distortion = FMath::Max(0.0, Error / N);
  Q.MeanOut = Out / N;
  return Q;
}

double Otsu(const TArray<float> &Values, int32 Bins) {
  if (Values.Num() == 0) {
    return 0;
  }
  float Lo = TNumericLimits<float>::Max(), Hi = TNumericLimits<float>::Lowest();
  for (const float V : Values) {
    Lo = FMath::Min(Lo, V);
    Hi = FMath::Max(Hi, V);
  }
  if (Hi - Lo < 1e-9f) {
    return Hi;
  }
  TArray<double> Histogram;
  Histogram.SetNumZeroed(Bins);
  const double Scale = Bins / double(Hi - Lo);
  for (const float V : Values) {
    ++Histogram[FMath::Clamp(int32((V - Lo) * Scale), 0, Bins - 1)];
  }
  const double Total = Values.Num();
  double SumAll = 0;
  for (int32 B = 0; B < Bins; ++B) {
    SumAll += B * Histogram[B];
  }
  // The split t maximising w0 w1 (mu0 - mu1)^2, the between-class variance; the threshold is the edge above bin t. Every
  // split inside an empty gap between the classes scores the same, so the run of best splits is kept and the threshold
  // put at its middle, the widest margin from both classes.
  double W0 = 0, Sum0 = 0, Best = -1;
  int32 First = 0, Last = 0;
  for (int32 B = 0; B + 1 < Bins; ++B) {
    W0 += Histogram[B];
    Sum0 += B * Histogram[B];
    const double W1 = Total - W0;
    if (W0 <= 0 || W1 <= 0) {
      continue;
    }
    const double Mu0 = Sum0 / W0, Mu1 = (SumAll - Sum0) / W1;
    const double Between = W0 * W1 * (Mu0 - Mu1) * (Mu0 - Mu1);
    if (Between > Best * (1 + 1e-12)) {
      Best = Between;
      First = Last = B;
    } else if (Between >= Best * (1 - 1e-12) && Last == B - 1) {
      Last = B;
    }
  }
  return Lo + (0.5 * (First + Last) + 1) / Scale;
}
} // namespace McpToonLook
