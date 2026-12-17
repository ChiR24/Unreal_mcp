// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Orbits/McpOrbit.h"

class AActor;
class UBlueprint;
class UWorld;

// The orbit director: an Actor Blueprint whose graph (McpOrbitRecipe.cpp) moves the bodies, and whose variables hold
// the system it moves. compile_orbits writes it; audit_orbits reads the system back from the placed director, so the
// proof is of what the game will run, not of what was asked. The system is the Blueprint's class defaults, so each
// director has a Blueprint of its own: by default <BlueprintRoot>/<level>/BP_<director> (McpPhysicsDirector).
namespace McpOrbit
{
inline const TCHAR* const Tag = TEXT("EngineWire orbits");
inline const TCHAR* const Role = TEXT("orbit director");
inline const TCHAR* const BlueprintRoot = TEXT("/Game/Orbits");

/** The graph this plugin writes, kept as the director's OrbitRecipe class default. 2: Kepler's equation solved by
 *  Markley's method with no loop. A director without it was compiled before the recipe was versioned, by a graph whose
 *  eight Newton steps from E = M leave a body far off its orbit above about e = 0.99; one with another value runs another
 *  graph. Either way the proof would not be of what the game runs, so ReadDirector refuses it (compile it again). Raise
 *  it whenever the graph's motion changes. */
constexpr int32 RecipeVersion = 2;

namespace Vars
{
inline const TCHAR* const Recipe = TEXT("OrbitRecipe");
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
inline const TCHAR* const Build = TEXT("Orbit"); // OrbitBuild and OrbitLevelBuild (McpPhysicsDirector::AddBuildVariables)
} // namespace Vars

/** The recipe that writes System into a director Blueprint. */
TSharedPtr<FJsonObject> DirectorRecipe(const FSystem& System);

/** The system a placed director runs, read from its variables as stored: a, e, b, the mean motion, M0 and the axes P
 *  and Q are what the game evaluates and what is proved; the angles are recovered from P and Q, the parents' mu from
 *  the mean motion. False with Why and Code BUILD_MISMATCH when the level holds another compile than its class
 *  (McpPhysicsDirector::LevelHoldsBuild: in Play it moves nothing), DIRECTOR_OUTDATED when its class runs another
 *  graph than this plugin's (RecipeVersion), or NOT_AN_ORBIT_DIRECTOR when it holds no consistent system: an empty
 *  slot, a value that is not finite, a timeScale not above 0, or arrays that are not one Kepler ellipse to rounding
 *  (edited by hand). */
bool ReadDirector(const AActor& Director, FSystem& Out, FString& Why, FString& Code);

/** Whether A and B are one system to rounding: every value the game evaluates and the proof uses (the centre, its
 *  place, radius and keep-out, the time scale, and each body's actor, parent, a, e, b, n, M0, P, Q and radius). */
bool SameSystem(const FSystem& A, const FSystem& B);

/** Whether Class holds an orbit system (the director's arrays), whichever recipe wrote it. */
bool IsOrbitDirector(const UClass& Class);

/** The director a read means: with BlueprintPath, the one of that class named Name, else its only one
 *  (McpPhysicsDirector::Find); without, the orbit director named Name, else the only orbit director the caller may see.
 *  Null with Why and Code (BLUEPRINT_NOT_FOUND, NOT_AN_ACTOR_BLUEPRINT, ACTOR_NOT_FOUND, AMBIGUOUS_DIRECTOR). */
AActor* FindDirector(UWorld& World, const FString& BlueprintPath, const FString& Name, FString& Why, FString& Code);
} // namespace McpOrbit
