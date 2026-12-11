// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Toon/McpToonLook.h"
#include "Domains/Toon/McpToonLookTruth.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpToonLookTest, "EngineWire.Toon.Quantize", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Lloyd-Max against known answers: a uniform density's optimal quantiser is uniform (levels at the cell midpoints, error
// width^2 / 12 per cell); three separated clusters are found exactly; the mean is kept. Otsu splits a bimodal set
// in the middle of the gap between its modes. The audit's outline and exposure measures report no samples as such.
bool FMcpToonLookTest::RunTest(const FString &) {
  using namespace McpToonLook;
  TArray<float> Uniform;
  for (int32 I = 0; I < 40000; ++I) {
    Uniform.Add(-4.f + 8.f * (I + 0.5f) / 40000.f);
  }
  const FQuantizer U = LloydMax(Uniform, 4);
  TestEqual(TEXT("four levels"), U.Levels.Num(), 4);
  TestTrue(TEXT("uniform levels at -3, -1, 1, 3"), FMath::Abs(U.Levels[0] + 3) < 0.01 && FMath::Abs(U.Levels[1] + 1) < 0.01 && FMath::Abs(U.Levels[2] - 1) < 0.01 &&
                                                      FMath::Abs(U.Levels[3] - 3) < 0.01);
  TestTrue(TEXT("uniform thresholds at -2, 0, 2"), FMath::Abs(U.Thresholds[0] + 2) < 0.01 && FMath::Abs(U.Thresholds[1]) < 0.01 && FMath::Abs(U.Thresholds[2] - 2) < 0.01);
  TestTrue(TEXT("uniform distortion width^2 / 12"), FMath::Abs(U.Distortion - 4.0 / 12.0) < 0.005);
  TestTrue(TEXT("mean kept"), FMath::Abs(U.MeanOut - U.MeanIn) < 1e-6);

  TArray<float> Clusters;
  for (int32 I = 0; I < 3000; ++I) {
    Clusters.Add((I % 3 == 0 ? -5.f : I % 3 == 1 ? 0.f : 2.f) + 0.01f * ((I * 7919) % 11 - 5));
  }
  const FQuantizer C = LloydMax(Clusters, 3);
  TestTrue(TEXT("clusters found"), FMath::Abs(C.Levels[0] + 5) < 0.02 && FMath::Abs(C.Levels[1]) < 0.02 && FMath::Abs(C.Levels[2] - 2) < 0.02);
  TestTrue(TEXT("each a third"), FMath::Abs(C.Shares[0] - 1.0 / 3) < 0.01 && FMath::Abs(C.Shares[2] - 1.0 / 3) < 0.01);
  // The error left is the clusters' own spread: the mean square of 0.01 * (k - 5) over k = 0..10, 0.001.
  TestTrue(TEXT("clusters: only their own spread is left"), FMath::Abs(C.Distortion - 0.001) < 0.0001);
  const FQuantizer One = LloydMax(Clusters, 1);
  TestTrue(TEXT("one band is the mean"), One.Levels.Num() == 1 && FMath::Abs(One.Levels[0] - One.MeanIn) < 1e-6 && One.Thresholds.Num() == 0);
  TestEqual(TEXT("nothing to quantise"), LloydMax(TArray<float>(), 3).Levels.Num(), 0);

  TArray<float> Bimodal;
  for (int32 I = 0; I < 1000; ++I) {
    Bimodal.Add(I < 900 ? -5.f + 0.2f * (I % 10) / 10.f : -1.f + 0.4f * (I % 10) / 10.f);
  }
  const double T = Otsu(Bimodal);
  // The modes end at -4.82 and begin at -1: the split is the middle of the gap, about -2.91.
  TestTrue(TEXT("Otsu splits in the middle of the gap"), FMath::Abs(T + 2.91) < 0.05);
  TestEqual(TEXT("Otsu of one value is that value"), Otsu(TArray<float>{2.f, 2.f}), 2.0);

  // The audit's measures, each on its own samples: a close view of one folded mesh has folds outlined and no silhouette,
  // which still measures the outline's precision and width; a log-average over no pixel is 0, no measurement.
  FTruth Folds;
  Folds.Silhouette.Init(false, 64);
  Folds.Any.Init(false, 64);
  TArray<bool> Ink;
  Ink.Init(false, 64);
  for (int32 Y = 0; Y < 8; ++Y) {
    Folds.Any[Y * 8 + 4] = Ink[Y * 8 + 4] = true;
  }
  const FOutlineScore O = ScoreOutline(Folds, Ink, FIntPoint(8, 8), 1.0);
  TestEqual(TEXT("no silhouette: recall has no sample"), O.Silhouettes, 0);
  TestTrue(TEXT("the fold outlined: precision and width measured"), O.Drawn == 8 && O.Covered == 8 && O.Precision == 1.0 && O.Width == 1.0);
  TArray<FLinearColor> Grey;
  Grey.Init(FLinearColor(0.5f, 0.5f, 0.5f), 64);
  TArray<bool> Everywhere;
  Everywhere.Init(true, 64);
  TestEqual(TEXT("a log-average over no pixel is no measurement"), LogAverage(Grey, Everywhere), 0.0);
  TestTrue(TEXT("a log-average over pixels is one"), LogAverage(Grey, Ink) > 0.0);
  return true;
}
#endif
