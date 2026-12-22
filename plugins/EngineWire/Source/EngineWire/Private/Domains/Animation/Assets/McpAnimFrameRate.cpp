// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Animation/Assets/McpAnimProceduralTracks.h"

#include "Animation/AnimSequence.h"

namespace McpAnimationHandlers {
FFrameRate McpFrameRateOf(double Rate) {
  // The broadcast rates as the engine names them (24000/1001 and so on); a whole rate as itself; else in thousandths.
  for (const int32 Whole : {24, 30, 48, 60, 120, 240}) {
    if (FMath::Abs(Rate - Whole * 1000.0 / 1001.0) < 1e-3) {
      return FFrameRate(Whole * 1000, 1001);
    }
  }
  if (FMath::Abs(Rate - FMath::RoundToDouble(Rate)) < 1e-6) {
    return FFrameRate(FMath::Max(1, FMath::RoundToInt(Rate)), 1);
  }
  return FFrameRate(FMath::Max(1, FMath::RoundToInt(Rate * 1000.0)), 1000);
}

int64 McpFrameRateBridge(const FFrameRate &Current, const FFrameRate &Target) {
  const int64 FrameRate = Target.Denominator == 1 ? Target.Numerator : 0;
  if (FrameRate <= 0 || Current.Denominator <= 0 || Current.Numerator <= 0 || Target.IsMultipleOf(Current) || Target.IsFactorOf(Current)) {
    return 0;
  }
  // Current reduced to A/B: the least common multiple of A/B and FrameRate is lcm(A, FrameRate) fps (29.97 and 120
  // meet at 30000), counted in 64 bits.
  const int64 A = Current.Numerator / FMath::Max(1, FMath::GreatestCommonDivisor(Current.Numerator, Current.Denominator));
  const int64 Bridge = A / FMath::Max<int64>(1, FMath::GreatestCommonDivisor(A, FrameRate)) * FrameRate;
  return Bridge <= MAX_int32 ? Bridge : -1;
}

bool McpCanReachFrameRate(const UAnimSequence *Sequence, const FFrameRate &Target, FString *OutError) {
  const FFrameRate Current = Sequence->GetDataModel()->GetFrameRate();
  // A fractional target is first given a length both grids hold: Target.Denominator x Current frames, reduced.
  const int64 Across = Target.Denominator > 1 && Current.Denominator == 1 ? int64(Target.Denominator) * Current.Numerator : 0;
  const bool bFits = McpFrameRateBridge(Current, Target) >= 0 && Across / FMath::Max<int64>(1, FMath::GreatestCommonDivisor(int64(Target.Numerator), Across)) <= MAX_int32;
  if (!bFits && OutError) {
    *OutError = FString::Printf(TEXT("%s fps cannot be reached from the sequence's %s fps: the rate both meet at passes what a frame rate holds. Nothing was changed."),
                                *Target.ToPrettyText().ToString(), *Current.ToPrettyText().ToString());
  }
  return bFits;
}
} // namespace McpAnimationHandlers
