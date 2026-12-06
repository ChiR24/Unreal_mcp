// Copyright (c) 2025 EngineWire Contributors
// The boss's Blueprint variables by name.
#pragma once

#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"

namespace McpBoss::Vars {
// Tunables (instance-editable): the health, the engage radius, each attack, each phase, and the loops one after another.
inline const TCHAR *const MaxHealth = TEXT("BossMaxHealth"), *const EngageRadius = TEXT("BossEngageRadius");
inline const TCHAR *const AttackName = TEXT("BossAttackName"), *const Tele = TEXT("BossAttackTelegraph"), *const Active = TEXT("BossAttackActive");
inline const TCHAR *const Recovery = TEXT("BossAttackRecovery"), *const Damage = TEXT("BossAttackDamage"), *const Radius = TEXT("BossAttackRadius");
inline const TCHAR *const Punish = TEXT("BossAttackPunish");
inline const TCHAR *const PhaseName = TEXT("BossPhaseName"), *const Below = TEXT("BossPhaseBelow"), *const Transition = TEXT("BossPhaseTransition");
inline const TCHAR *const Start = TEXT("BossPhaseStart"), *const Length = TEXT("BossPhaseLength");
inline const TCHAR *const LoopAttack = TEXT("BossLoopAttack"), *const LoopIdle = TEXT("BossLoopIdle");
// The fairness rules it was compiled for, in steps: telegraph, gap, punish, shortest loop, longest loop, idle.
inline const TCHAR *const Rules = TEXT("BossRules");
// State.
inline const TCHAR *const Health = TEXT("BossHealth"), *const Phase = TEXT("BossPhase"), *const Slot = TEXT("BossSlot");
inline const TCHAR *const Stage = TEXT("BossStage"), *const Left = TEXT("BossLeft"), *const Dead = TEXT("BossDead");
inline const TCHAR *const Turned = TEXT("BossTurned"), *const Fired = TEXT("BossFired"), *const Warned = TEXT("BossWarned");
inline const TCHAR *const Engaged = TEXT("BossEngaged");
} // namespace McpBoss::Vars
