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
inline const TCHAR *const LightAware = TEXT("StealthLightAware"), *const DarkLux = TEXT("StealthDarkLux"), *const LitLux = TEXT("StealthLitLux");
inline const TCHAR *const DarkFactor = TEXT("StealthDarkFactor"), *const AmbientLux = TEXT("StealthAmbientLux"), *const Hear = TEXT("StealthCanHear");
inline const TCHAR *const Stride = TEXT("StealthStrideLength");
inline const TCHAR *const StepDb = TEXT("StealthStepLoudness"), *const StepSpeed = TEXT("StealthStepSpeed"), *const QuietSpeed = TEXT("StealthQuietSpeed");
inline const TCHAR *const CrouchDb = TEXT("StealthCrouchLoudness"), *const HearAt = TEXT("StealthHearThreshold"), *const HearSpan = TEXT("StealthHearSpan");
inline const TCHAR *const WallDb = TEXT("StealthWallLoss"), *const HearGain = TEXT("StealthHearGain"), *const HearCap = TEXT("StealthHearCap");
inline const TCHAR *const SurfaceDb = TEXT("StealthSurfaceLoudness");
inline const TCHAR *const LightSamples = TEXT("StealthLightSamples"), *const BodySpan = TEXT("StealthBodySpan");
// State.
inline const TCHAR *const Time = TEXT("StealthTime"), *const Alertness = TEXT("StealthAlertness"), *const Unseen = TEXT("StealthUnseen");
inline const TCHAR *const State = TEXT("StealthState"), *const Changed = TEXT("StealthChanged"), *const Seen = TEXT("StealthSeen");
inline const TCHAR *const LastKnown = TEXT("StealthLastKnown"), *const Base = TEXT("StealthBase"), *const BaseYaw = TEXT("StealthBaseYaw");
inline const TCHAR *const Lights = TEXT("StealthLights"), *const LightsAge = TEXT("StealthLightsAge"), *const Lux = TEXT("StealthLux"), *const Lit = TEXT("StealthLit");
inline const TCHAR *const Heard = TEXT("StealthHeard"), *const HeardAt = TEXT("StealthHeardAt"), *const HeardNow = TEXT("StealthHeardNow");
inline const TCHAR *const Noise = TEXT("StealthNoise"), *const NoiseAt = TEXT("StealthNoiseAt"), *const Watched = TEXT("StealthWatched");
// Pose's and the senses' working values.
inline const TCHAR *const Cycle = TEXT("StealthCycle"), *const Into = TEXT("StealthInto"), *const Found = TEXT("StealthFound");
inline const TCHAR *const At = TEXT("StealthAt"), *const Yaw = TEXT("StealthYaw");
inline const TCHAR *const Part = TEXT("StealthLightPart"), *const ShadowEnd = TEXT("StealthShadowEnd"), *const LightWay = TEXT("StealthLightWay");
inline const TCHAR *const CosOuter = TEXT("StealthCosOuter"), *const CosInner = TEXT("StealthCosInner"), *const IsSpot = TEXT("StealthIsSpot");
inline const TCHAR *const RectWay = TEXT("StealthRectWay"), *const RectMin = TEXT("StealthRectMin"), *const RectMax = TEXT("StealthRectMax");
inline const TCHAR *const RectOrigin = TEXT("StealthRectOrigin"), *const RectNormal = TEXT("StealthRectNormal"), *const RectSum = TEXT("StealthRectSum");
inline const TCHAR *const RectCorners = TEXT("StealthRectCorners"), *const RectClipped = TEXT("StealthRectClipped");
inline const TCHAR *const Walked = TEXT("StealthWalked"), *const HeardFor = TEXT("StealthHeardFor"), *const Falls = TEXT("StealthFalls");
inline const TCHAR *const Through = TEXT("StealthThrough"), *const Walls = TEXT("StealthWalls"), *const Counting = TEXT("StealthCounting");
// StealthCrossings (McpStealthWallGraphs.cpp): the walls of one actor, the point traced on from, and whether to go on.
inline const TCHAR *const Crossed = TEXT("StealthCrossed"), *const CrossFrom = TEXT("StealthCrossFrom"), *const Crossing = TEXT("StealthCrossing");
// StealthBodyLight (McpStealthBodyGraphs.cpp): the target's half height and the lux summed over its body.
inline const TCHAR *const BodyHalf = TEXT("StealthBodyHalf"), *const BodySum = TEXT("StealthBodySum");
inline const TCHAR *const HearDb = TEXT("StealthHearDb"), *const Crouching = TEXT("StealthCrouching"), *const SurfaceNow = TEXT("StealthSurfaceNow");
} // namespace McpStealth::Vars
