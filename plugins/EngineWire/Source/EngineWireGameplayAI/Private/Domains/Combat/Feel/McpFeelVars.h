// Copyright (c) 2025 EngineWire Contributors
// The combat feel's Blueprint variables by name, and reads and writes of them on a class default or a placed pawn.
#pragma once

#include "CoreMinimal.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"

namespace McpFeel {
namespace Vars {
// The moveset, one entry per move (Chain: per move, one per input), and per input.
inline const TCHAR *const Names = TEXT("FeelNames"), *const Keys = TEXT("FeelKeys"), *const Starts = TEXT("FeelStarts"), *const Chain = TEXT("FeelChain");
inline const TCHAR *const Startup = TEXT("FeelStartup"), *const Active = TEXT("FeelActive"), *const Recovery = TEXT("FeelRecovery");
inline const TCHAR *const CancelFrom = TEXT("FeelCancelFrom"), *const CancelTo = TEXT("FeelCancelTo"), *const Hitstop = TEXT("FeelHitstop");
inline const TCHAR *const Damage = TEXT("FeelDamage"), *const Range = TEXT("FeelRange"), *const Arc = TEXT("FeelArc"), *const Height = TEXT("FeelHeight");
inline const TCHAR *const Knock = TEXT("FeelKnockback"), *const Lift = TEXT("FeelLift"), *const Shake = TEXT("FeelShake");
// Tunables.
inline const TCHAR *const Buffer = TEXT("FeelBuffer"), *const ShakeAngle = TEXT("FeelShakeAngle"), *const ShakeDecay = TEXT("FeelShakeDecay");
inline const TCHAR *const FreezeDilation = TEXT("FeelFreezeDilation"), *const TargetClass = TEXT("FeelTargetClass");
inline const TCHAR *const TeamVariable = TEXT("FeelTeamVariable");
// State.
inline const TCHAR *const Move = TEXT("FeelMove"), *const Frame = TEXT("FeelFrame"), *const Buffered = TEXT("FeelBuffered"), *const BufferAge = TEXT("FeelBufferAge");
inline const TCHAR *const Freeze = TEXT("FeelFreeze"), *const Hits = TEXT("FeelHits"), *const Trauma = TEXT("FeelTrauma"), *const Pending = TEXT("FeelPending");
inline const TCHAR *const HitThisSwing = TEXT("FeelHitThisSwing"), *const Frozen = TEXT("FeelFrozen"), *const NewHits = TEXT("FeelNewHits");
inline const TCHAR *const ShakePitch = TEXT("FeelShakePitch"), *const ShakeYaw = TEXT("FeelShakeYaw"), *const ShakeRoll = TEXT("FeelShakeRoll");
inline const TCHAR *const Camera = TEXT("FeelCamera");
} // namespace Vars
} // namespace McpFeel
