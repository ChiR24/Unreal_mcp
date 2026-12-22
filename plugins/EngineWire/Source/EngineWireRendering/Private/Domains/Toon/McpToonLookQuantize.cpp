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
  for (int32 I = 0; I < N; ++I) {
    Q.Distinct += I == 0 || Sorted[I] != Sorted[I - 1];
  }
  // Each cell's values, [X, Y) of Sorted, between the thresholds; its mean and its squared error about it.
  const auto Cells = [&]() {
    TArray<FIntPoint> Out;
    for (int32 B = 0; B < Bands; ++B) {
      Out.Add(FIntPoint(B == 0 ? 0 : Below(Q.Thresholds[B - 1]), B + 1 == Bands ? N : Below(Q.Thresholds[B])));
    }
    return Out;
  };
  const auto Mean = [&](const FIntPoint &C) { return (Prefix[C.Y] - Prefix[C.X]) / (C.Y - C.X); };
  const auto Error = [&](const FIntPoint &C) { return Prefix2[C.Y] - Prefix2[C.X] - (Prefix[C.Y] - Prefix[C.X]) * Mean(C); };
  const auto Midpoints = [&Q, Bands]() {
    for (int32 B = 0; B + 1 < Bands; ++B) {
      Q.Thresholds[B] = 0.5 * (Q.Levels[B] + Q.Levels[B + 1]);
    }
  };
  // Start at the quantiles.
  Q.Levels.SetNum(Bands);
  for (int32 B = 0; B < Bands; ++B) {
    const int32 Lo = int64(N) * B / Bands, Hi = FMath::Max(Lo + 1, int32(int64(N) * (B + 1) / Bands));
    Q.Levels[B] = Mean(FIntPoint(Lo, Hi));
  }
  Q.Thresholds.SetNum(Bands - 1);
  for (Q.Iterations = 0; Q.Iterations < MaxIterations; ++Q.Iterations) {
    Midpoints();
    TArray<FIntPoint> Held = Cells().FilterByPredicate([](const FIntPoint &C) { return C.Y > C.X; });
    // A cell left empty (repeated values seed equal levels, and a step can empty a cell) takes the upper part of the
    // held cell with the most squared error that holds two distinct values, split at its mean.
    while (Held.Num() < Bands) {
      int32 Worst = INDEX_NONE;
      for (int32 C = 0; C < Held.Num(); ++C) {
        if (Sorted[Held[C].X] < Sorted[Held[C].Y - 1] && (Worst == INDEX_NONE || Error(Held[C]) > Error(Held[Worst]))) {
          Worst = C;
        }
      }
      if (Worst == INDEX_NONE) {
        break; // every held cell is one value: fewer distinct values than cells
      }
      const FIntPoint Split = Held[Worst];
      const int32 AtMean = Below(Mean(Split));
      const int32 K = AtMean > Split.X && AtMean < Split.Y ? AtMean : int32(Algo::UpperBound(Sorted, Sorted[Split.X]));
      Held[Worst].Y = K;
      Held.Insert(FIntPoint(K, Split.Y), Worst + 1);
    }
    // Cells no distinct value is left for stay empty below the lowest: their levels equal its, so they draw as it does.
    TArray<double> Levels;
    Levels.Init(Mean(Held[0]), Bands - Held.Num());
    for (const FIntPoint &C : Held) {
      Levels.Add(Mean(C));
    }
    double Moved = 0;
    for (int32 B = 0; B < Bands; ++B) {
      Moved = FMath::Max(Moved, FMath::Abs(Levels[B] - Q.Levels[B]));
    }
    Q.Levels = Levels;
    if (Moved < 1e-6) {
      break;
    }
  }
  Midpoints();
  // Each cell's share, the squared error, the hard bands' mean (each value at its cell's level).
  Q.Shares.SetNum(Bands);
  double Squared = 0, Out = 0;
  const TArray<FIntPoint> Final = Cells();
  for (int32 B = 0; B < Bands; ++B) {
    const FIntPoint &C = Final[B];
    const double Count = C.Y - C.X, Sum = Prefix[C.Y] - Prefix[C.X], Sum2 = Prefix2[C.Y] - Prefix2[C.X];
    const double L = Q.Levels[B];
    Q.Shares[B] = Count / N;
    Squared += Sum2 - 2 * L * Sum + Count * L * L;
    Out += Count * L;
  }
  Q.Distortion = FMath::Max(0.0, Squared / N);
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
