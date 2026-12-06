// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Animation/Assets/McpAnimProceduralTracks.h"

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
} // namespace McpAnimationHandlers
