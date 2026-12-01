// Copyright (c) 2025 EngineWire Contributors
// The weapon's Blueprint variables by name.
#pragma once

#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"

namespace McpWeapon {
namespace Vars {
// Tunables (instance-editable).
inline const TCHAR *const Mode = TEXT("WeaponMode"), *const Rpm = TEXT("WeaponRpm"), *const Burst = TEXT("WeaponBurst"), *const Magazine = TEXT("WeaponMagazine");
inline const TCHAR *const ReloadFrames = TEXT("WeaponReloadFrames"), *const KickPitch = TEXT("WeaponKickPitch"), *const KickYaw = TEXT("WeaponKickYaw");
inline const TCHAR *const RecoverDelay = TEXT("WeaponRecoverDelay"), *const Recover = TEXT("WeaponRecover");
inline const TCHAR *const SpreadBase = TEXT("WeaponSpreadBase"), *const SpreadPerShot = TEXT("WeaponSpreadPerShot"), *const SpreadMax = TEXT("WeaponSpreadMax");
inline const TCHAR *const SpreadDecay = TEXT("WeaponSpreadDecay"), *const Damage = TEXT("WeaponDamage"), *const FalloffNear = TEXT("WeaponFalloffNear");
inline const TCHAR *const FalloffFar = TEXT("WeaponFalloffFar"), *const FalloffMin = TEXT("WeaponFalloffMin"), *const Speed = TEXT("WeaponSpeed");
inline const TCHAR *const GravityZ = TEXT("WeaponGravityZ"), *const MaxSpeed = TEXT("WeaponMaxSpeed"), *const Life = TEXT("WeaponLife");
inline const TCHAR *const SightHeight = TEXT("WeaponSightHeight"), *const ZeroRange = TEXT("WeaponZeroRange"), *const Range = TEXT("WeaponRange");
inline const TCHAR *const Zero = TEXT("WeaponZero"), *const Projectile = TEXT("WeaponProjectile"), *const TargetHealth = TEXT("WeaponTargetHealth");
inline const TCHAR *const FireKey = TEXT("WeaponFireKey"), *const ReloadKey = TEXT("WeaponReloadKey"), *const Segments = TEXT("WeaponSegments");
// State.
inline const TCHAR *const Cooldown = TEXT("WeaponCooldown"), *const Spread = TEXT("WeaponSpread"), *const RecoilPitch = TEXT("WeaponRecoilPitch");
inline const TCHAR *const RecoilYaw = TEXT("WeaponRecoilYaw"), *const Ammo = TEXT("WeaponAmmo"), *const Reload = TEXT("WeaponReload"), *const Shot = TEXT("WeaponShot");
inline const TCHAR *const BurstLeft = TEXT("WeaponBurstLeft"), *const Since = TEXT("WeaponSince"), *const Shots = TEXT("WeaponShots"), *const Held = TEXT("WeaponHeld");
inline const TCHAR *const Fired = TEXT("WeaponFired"), *const Press = TEXT("WeaponPress"), *const Tapped = TEXT("WeaponTapped");
// The event graph's: the keys, the view kick already turned, the last hit, and dry (shots change state only).
inline const TCHAR *const FireDown = TEXT("WeaponFireDown"), *const ReloadPending = TEXT("WeaponReloadPending");
inline const TCHAR *const AppliedPitch = TEXT("WeaponAppliedPitch"), *const AppliedYaw = TEXT("WeaponAppliedYaw");
inline const TCHAR *const Direction = TEXT("WeaponDirection"), *const Origin = TEXT("WeaponOrigin");
inline const TCHAR *const LastHit = TEXT("WeaponLastHit"), *const Dry = TEXT("WeaponDry"), *const TraceDone = TEXT("WeaponTraceDone");
} // namespace Vars
} // namespace McpWeapon
