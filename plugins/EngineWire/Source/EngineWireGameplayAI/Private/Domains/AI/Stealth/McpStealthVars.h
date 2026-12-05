// Copyright (c) 2025 EngineWire Contributors
// The guard's Blueprint variables by name.
#pragma once

#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"

namespace McpStealth::Vars {
// Tunables (instance-editable).
inline const TCHAR *const EyeHeight = TEXT("StealthEyeHeight"), *const Near = TEXT("StealthNear"), *const Far = TEXT("StealthFar");
inline const TCHAR *const Focus = TEXT("StealthFocus"), *const Peripheral = TEXT("StealthPeripheral"), *const PeripheralFactor = TEXT("StealthPeripheralFactor");
inline const TCHAR *const CrouchFactor = TEXT("StealthCrouchFactor"), *const Gain = TEXT("StealthGain"), *const Decay = TEXT("StealthDecay");
inline const TCHAR *const ForgetSteps = TEXT("StealthForgetSteps"), *const SuspiciousAt = TEXT("StealthSuspiciousAt"), *const AlertAt = TEXT("StealthAlertAt");
inline const TCHAR *const CalmAt = TEXT("StealthCalmAt"), *const Route = TEXT("StealthRoute"), *const Speed = TEXT("StealthSpeed"), *const Wait = TEXT("StealthWait");
inline const TCHAR *const ScanAngle = TEXT("StealthScanAngle"), *const ScanPeriod = TEXT("StealthScanPeriod"), *const Phase = TEXT("StealthPhase");
inline const TCHAR *const GroundOffset = TEXT("StealthGroundOffset"), *const Target = TEXT("StealthTarget");
// State.
inline const TCHAR *const Time = TEXT("StealthTime"), *const Alertness = TEXT("StealthAlertness"), *const Unseen = TEXT("StealthUnseen");
inline const TCHAR *const State = TEXT("StealthState"), *const Changed = TEXT("StealthChanged"), *const Seen = TEXT("StealthSeen");
inline const TCHAR *const LastKnown = TEXT("StealthLastKnown"), *const Base = TEXT("StealthBase"), *const BaseYaw = TEXT("StealthBaseYaw");
// Pose's working values.
inline const TCHAR *const Cycle = TEXT("StealthCycle"), *const Into = TEXT("StealthInto"), *const Found = TEXT("StealthFound");
inline const TCHAR *const At = TEXT("StealthAt"), *const Yaw = TEXT("StealthYaw");
} // namespace McpStealth::Vars
