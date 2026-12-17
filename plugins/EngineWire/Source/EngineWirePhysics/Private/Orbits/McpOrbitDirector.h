// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Orbits/McpOrbit.h"

class AActor;
class UBlueprint;
class UWorld;

// The orbit director: an Actor Blueprint whose graph (McpOrbitRecipe.cpp) moves the bodies, and whose variables hold
// the system it moves. compile_orbits writes it; audit_orbits reads the system back from the placed director, so the
// proof is of what the game will run, not of what was asked.
namespace McpOrbit
{
inline const TCHAR* const Tag = TEXT("EngineWire orbits");

namespace Vars
{
inline const TCHAR* const Bodies = TEXT("OrbitBodies");
inline const TCHAR* const Centre = TEXT("OrbitCentre");
inline const TCHAR* const CentreAt = TEXT("OrbitCentreAt");
inline const TCHAR* const TimeScale = TEXT("OrbitTimeScale");
inline const TCHAR* const CentreRadius = TEXT("OrbitCentreRadius");
inline const TCHAR* const KeepOut = TEXT("OrbitKeepOut");
inline const TCHAR* const Radii = TEXT("OrbitRadius");
inline const TCHAR* const Clock = TEXT("OrbitClock");
inline const TCHAR* const Parent = TEXT("OrbitParent");
inline const TCHAR* const A = TEXT("OrbitA");
inline const TCHAR* const E = TEXT("OrbitE");
inline const TCHAR* const B = TEXT("OrbitB");
inline const TCHAR* const N = TEXT("OrbitN");
inline const TCHAR* const M0 = TEXT("OrbitM0");
inline const TCHAR* const Px = TEXT("OrbitPx");
inline const TCHAR* const Py = TEXT("OrbitPy");
inline const TCHAR* const Pz = TEXT("OrbitPz");
inline const TCHAR* const Qx = TEXT("OrbitQx");
inline const TCHAR* const Qy = TEXT("OrbitQy");
inline const TCHAR* const Qz = TEXT("OrbitQz");
inline const TCHAR* const LocalM = TEXT("M");
inline const TCHAR* const LocalE = TEXT("E");
} // namespace Vars

/** The recipe that writes System into a director Blueprint. */
TSharedPtr<FJsonObject> DirectorRecipe(const FSystem& System);

/** The system a placed director runs, read from its variables as stored: a, e, b, the mean motion, M0 and the axes P
 *  and Q are what the game evaluates and what is proved; the angles are recovered from P and Q, the parents' mu from
 *  the mean motion. False with Why when the director holds no consistent system: an empty slot, a value that is not
 *  finite, a timeScale not above 0, or arrays that are not one Kepler ellipse to rounding (edited by hand). */
bool ReadDirector(const AActor& Director, FSystem& Out, FString& Why);
} // namespace McpOrbit
