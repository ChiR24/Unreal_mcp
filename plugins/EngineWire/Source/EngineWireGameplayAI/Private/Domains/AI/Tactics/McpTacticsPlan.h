// Copyright (c) 2025 EngineWire Contributors
// The squad's planner: a hierarchical task network (total-order, SHOP-style forward decomposition with backtracking
// over methods) for fire and maneuver. One soldier, the squad's leader, plans for all every planPeriod seconds and puts
// each soldier's order on its Blackboard (TacticsOrder); the tree runs the order.
//
// Domain, methods in the order they are tried:
//   Engage          -> [Moves, Rest]
//   Moves  Recover  (a free soldier is seen at crouch height)        -> [TakeCover, Escort]  every free exposed soldier hides
//          Advance  (a free soldier is farther than engageDistance,
//                    and fewer than maxBounders are advancing)       -> [Overwatch(K), Bound(B)]
//          Hold                                                      -> [Escort]
//   Escort Guard    (a soldier is advancing)                         -> [Overwatch(K)]
//          Recall   (a soldier is advancing)                         -> [Recall]             advancers go back to cover
//          Steady                                                    -> []
//   Overwatch(k)    k = 0 -> [] ; else the free, unordered, hidden soldier nearest the threat that sees it standing
//                   -> [Suppress(it), Overwatch(k - 1)] ; none: fails
//   Bound(b)        the free, unordered soldier farthest from the threat beyond engageDistance -> [Advance(it), More(b - 1)]
//   More(b)         b >= 1 and such a soldier -> [Advance(it), More(b - 1)] ; else -> []
//   Rest            every free, unordered soldier: Suppress when hidden and seeing the threat standing, else Hold.
// A soldier on its way to cover it was ordered to (Cover or Advance, its cover set and not yet reached) is not free: it
// keeps its order, except that Recall turns advancers back to cover. K is overwatch, B is maxBounders less the soldiers
// already advancing. So a soldier advances only while K squadmates in cover suppress the threat, and when they no longer
// can, the advance is called off.
// Bindings are not backtracked, and need not be: watchers must fire (hidden, seeing the threat standing) and bounders
// must be beyond engageDistance, so a watcher nearer than engageDistance is never a bounder and binding watchers
// nearest-first leaves the most soldiers to bound. The planner test holds this against every binding.
#pragma once

#include "Domains/AI/Tactics/McpTactics.h"

namespace McpTactics {
enum class EOrder : int32 { Hold = 0, Cover = 1, Advance = 2, Suppress = 3 };
const TCHAR *OrderName(int32 Order);

// What the leader measures of each soldier, in the order of its squad.
struct FSquadState {
  TArray<bool> Hidden; // the threat's eye cannot see the soldier's crouch eye
  TArray<bool> Peek;   // it can see the soldier's standing eye
  TArray<bool> Moving; // on its way to the cover its order sent it to
  TArray<double> Dist; // from the threat
  TArray<int32> Now;   // the order it runs
  int32 Num() const { return Hidden.Num(); }
  bool Valid() const { return Peek.Num() == Num() && Moving.Num() == Num() && Dist.Num() == Num() && Now.Num() == Num(); }
};

struct FPlan {
  TArray<int32> Orders;   // per soldier
  TArray<FString> Chosen; // the methods the planner took, in order
  int32 Backtracks = 0;   // methods whose decomposition failed after their precondition held
};
FPlan Plan(const FSpec &Spec, const FSquadState &State);
} // namespace McpTactics
