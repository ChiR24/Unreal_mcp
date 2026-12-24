#pragma once

#include "CoreMinimal.h"
#include "Foundation/McpCapabilityPrincipal.h"

// Several variables, functions or components added one after the other need one compile, the last one's, as when you add
// them all in the editor and press Compile once. Each compile takes every Blueprint that reads this one with it: two
// seconds and more for a game instance, and a batch of six variables made six. The batch holds the compile of an
// addition that another one follows, and sees to it afterwards when the last one had nothing to compile.
// Never for a caller held to content paths: what its next step may change is judged by the placed copies there are, and a
// copy in another team's level has a new component only once the Blueprint was compiled. With the compile held, a mesh
// given to the component an earlier step had added went to that copy unseen.
inline bool McpMayHoldCompiles() { return !McpCapabilityPrincipal::ActiveRequestIsPathRestricted(); }
inline int32 &McpCompileHolds() {
  static int32 Holds = 0;
  return Holds;
}
struct FMcpHoldCompiles {
  explicit FMcpHoldCompiles(bool bHold) : Held(bHold && McpMayHoldCompiles() ? 1 : 0) { McpCompileHolds() += Held; }
  ~FMcpHoldCompiles() { McpCompileHolds() -= Held; }
  FMcpHoldCompiles(const FMcpHoldCompiles &) = delete;
  FMcpHoldCompiles &operator=(const FMcpHoldCompiles &) = delete;
  const int32 Held;
};
