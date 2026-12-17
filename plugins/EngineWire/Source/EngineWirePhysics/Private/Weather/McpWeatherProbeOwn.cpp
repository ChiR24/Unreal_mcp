// Copyright (c) 2025 EngineWire Contributors
//
// The weather probes' labels, Blueprint and places (McpWeatherProbe.h), planned before the compile writes anything by
// the rules McpPhysicsDirector::PlanDirector plans a director by, for a set of probes <prefix>_<n> that share one
// Blueprint (PlanDirector plans one actor, whose Blueprint serves it alone): a label no other actor answers to, a
// Blueprint that serves no actor but this prefix's probes the caller may see, and each probe reused, replaced or placed.

#include "Weather/McpWeatherProbe.h"

#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"

namespace McpWeather
{
namespace
{
const TCHAR* const ProbeRole = TEXT("weather probe");
const TCHAR* const ProbePathParam = TEXT("probeBlueprintPath");
/** How many /Game/Weather/<level>/BP_<prefix>[_N] choices a default tries, as PlanDirector's default does. */
constexpr int32 ProbeBlueprintChoices = 32;

FString ProbeLabel(const FString& Prefix, int32 K) { return FString::Printf(TEXT("%s_%d"), *Prefix, K); }

/** Whether Actor is one of Prefix's probes in a level the caller may see: this compile's to reuse, replace or remove. */
bool ProbeOfPrefix(const AActor& Actor, const FString& Prefix)
{
    return IsProbe(Actor) && ProbeIndex(Actor.GetActorLabel(), Prefix) >= 0 && McpCapabilityPrincipal::ActiveRequestPermitsObject(&Actor);
}

/** Claim for the probes: false with Why and Code BLUEPRINT_IN_USE when Blueprint serves any actor but Prefix's probes. */
bool ServesProbesOnly(const UBlueprint& Blueprint, UWorld& World, const FString& Prefix, FString& Why, FString& Code)
{
    return McpPhysicsDirector::Claim(Blueprint, World, [&Prefix](const AActor& Each) { return ProbeOfPrefix(Each, Prefix); }, ProbeRole, Why, Code,
                                     ProbePathParam);
}

/** The default probe Blueprint: the one the first placed probe of Holders runs when it serves this prefix's probes
 *  alone, else the first OwnBlueprintPath choice that is free or serves no other actor. Something other than an Actor
 *  Blueprint at a choice moves on to the next; a choice the caller may not write refuses, as every later one lies in
 *  the same folder. */
bool DefaultProbePath(UWorld& World, const FString& Prefix, const TArray<AActor*>& Holders, FString& Out, FString& Why, FString& Code)
{
    AActor* const* First = Holders.FindByPredicate([](const AActor* Each) { return Each != nullptr; });
    if (const UBlueprint* Running = First ? UBlueprint::GetBlueprintFromClass((*First)->GetClass()) : nullptr)
    {
        FString Ignored, IgnoredCode;
        if (ServesProbesOnly(*Running, World, Prefix, Ignored, IgnoredCode) && McpPhysicsDirector::CanHoldActorBlueprint(Running->GetPathName(), ProbeRole, Ignored, IgnoredCode))
        {
            Out = Running->GetPathName();
            return true;
        }
    }
    for (int32 Nth = 1; Nth <= ProbeBlueprintChoices; ++Nth)
    {
        const FString Choice = McpPhysicsDirector::OwnBlueprintPath(World, TEXT("/Game/Weather"), Prefix, Nth);
        FString Missing, MissingCode;
        if (const UBlueprint* There = McpPhysicsDirector::ActorBlueprint(Choice, false, ProbeRole, Missing, MissingCode))
        {
            if (ServesProbesOnly(*There, World, Prefix, Missing, MissingCode))
            {
                Out = Choice;
                return true;
            }
            continue;
        }
        if (MissingCode == TEXT("NOT_AN_ACTOR_BLUEPRINT"))
        {
            continue;
        }
        if (!McpPhysicsDirector::CanHoldActorBlueprint(Choice, ProbeRole, Why, Code))
        {
            if (Code == TEXT("ASSET_ALREADY_EXISTS"))
            {
                continue;
            }
            return false;
        }
        Out = Choice;
        return true;
    }
    Why = FString::Printf(TEXT("The first %d probe Blueprints made for %s under /Game/Weather serve other actors: give the probes one (%s)."), ProbeBlueprintChoices,
                          *Prefix, ProbePathParam);
    Code = TEXT("BLUEPRINT_IN_USE");
    return false;
}
} // namespace

bool IsProbe(const AActor& Actor)
{
    const UClass* Class = Actor.GetClass();
    return Class && Class->FindPropertyByName(ProbeVars::Fraction) && Class->FindPropertyByName(ProbeVars::Flakes);
}

bool PlanProbePlaces(UWorld& World, const FString& Given, FProbeTest& Test, FString& Why, FString& Code)
{
    const FString& Prefix = Test.Prefix;
    // each probe's label names it in the Play test: any other actor answering to one, or a probe the caller may not
    // see, would leave the test naming two
    TArray<AActor*> Holders;
    for (int32 K = 0; K < Test.Chosen.Num(); ++K)
    {
        const FString Label = ProbeLabel(Prefix, K);
        AActor* Holder = McpActorAnsweringTo(&World, Label);
        if (Holder && !ProbeOfPrefix(*Holder, Prefix))
        {
            Why = McpCapabilityPrincipal::ActiveRequestPermitsObject(Holder)
                      ? FString::Printf(TEXT("An actor named '%s' already exists (%s) and is no weather probe: give the probes another probePrefix."), *Label, *Holder->GetPathName())
                      : FString::Printf(TEXT("An actor named '%s' already exists: give the probes another probePrefix."), *Label);
            Code = TEXT("ACTOR_NAME_TAKEN");
            return false;
        }
        Holders.Add(Holder);
    }
    Test.Path = Given;
    if (Test.Path.IsEmpty() && !DefaultProbePath(World, Prefix, Holders, Test.Path, Why, Code))
    {
        return false;
    }
    if (!McpPhysicsDirector::CanHoldActorBlueprint(Test.Path, ProbeRole, Why, Code))
    {
        return false;
    }
    FString Missing, MissingCode;
    const UBlueprint* At = McpPhysicsDirector::ActorBlueprint(Test.Path, false, ProbeRole, Missing, MissingCode);
    if (At && !ServesProbesOnly(*At, World, Prefix, Why, Code))
    {
        return false;
    }
    // a probe running this Blueprint is reused; one running another is replaced in its own level; a new one goes in the
    // current level: a level the caller may not change refuses here, before anything is written
    Test.Places.Reset();
    for (int32 K = 0; K < Test.Chosen.Num(); ++K)
    {
        McpPhysicsDirector::FDirectorPlan Place;
        Place.Name = ProbeLabel(Prefix, K);
        Place.Path = Test.Path;
        Place.IsKind = [](const AActor& Each) { return IsProbe(Each); };
        Place.Existing = Holders[K];
        Place.bReplace = Holders[K] && (!At || !At->GeneratedClass || !Holders[K]->IsA(At->GeneratedClass));
        if (!Holders[K] || Place.bReplace)
        {
            ULevel* Level = Place.bReplace ? Holders[K]->GetLevel() : World.GetCurrentLevel();
            if (!Level || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Level))
            {
                Why = TEXT("The level a weather probe would be placed in is outside this caller's paths. Nothing was changed.");
                Code = TEXT("PATH_NOT_PERMITTED");
                return false;
            }
            Place.Level = Level;
        }
        Test.Places.Add(MoveTemp(Place));
    }
    return true;
}
} // namespace McpWeather
