#pragma once

#include "CoreMinimal.h"
#include "Engine/Blueprint.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Kismet2/BlueprintEditorUtils.h"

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

// At each wire drawn or cut and each value set the engine marks the whole Blueprint changed: every node of every graph drops what it keeps, and the
// class lists its changed properties anew. For each formula taken out it makes the skeleton anew. One line changed in an event of 700 nodes took four
// seconds of that. While one of these lives the engine leaves it out, as for a Blueprint it is making, and does it once at the end. Not for what needs
// the skeleton of now, such as a call to an event made a moment ago.
struct FMcpHoldMarks {
  explicit FMcpHoldMarks(UBlueprint &InBlueprint) : Blueprint(InBlueprint), Status(InBlueprint.Status) {
    Blueprint.Modify(); // first: undo gives back the status it is recorded with
    Blueprint.Status = BS_BeingCreated;
  }
  ~FMcpHoldMarks() {
    Blueprint.Status = Status;
    FBlueprintEditorUtils::MarkBlueprintAsModified(&Blueprint);
  }
  FMcpHoldMarks(const FMcpHoldMarks &) = delete;
  FMcpHoldMarks &operator=(const FMcpHoldMarks &) = delete;
  UBlueprint &Blueprint;
  const TEnumAsByte<EBlueprintStatus> Status;
};
