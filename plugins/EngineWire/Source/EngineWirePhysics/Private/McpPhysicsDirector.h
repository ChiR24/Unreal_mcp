// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Misc/SecureHash.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class FJsonValue;
class ULevel;
class UBlueprint;
class UClass;
class UWorld;

namespace McpBlueprintBehaviour
{
struct FAuthorResult;
struct FSnapshot;
}
namespace McpRecipeSteps
{
struct FWriter;
}

// The director actors the Physics pack's compilers write and place (orbits, flight, fire, puzzle, soil, the vehicle
// driver, the weather probes): an Actor Blueprint made where none is yet, and the placed instance of it.
//
// A compile writes what it compiled (a grid, an aircraft, a plan) as its Blueprint's class defaults and graph, which
// every instance of the class reads. So one class serves one compile's actors: by default each director gets a
// Blueprint of its own (OwnBlueprintPath), and a compile refuses to write a class that already serves an actor it does
// not own (Claim), since writing it would silently change that actor's game too.
namespace McpPhysicsDirector
{
/** The Actor Blueprint at Path, made when nothing is there and bMake; Role names it in errors ("orbit director"). */
UBlueprint* ActorBlueprint(const FString& Path, bool bMake, const TCHAR* Role, FString& Why, FString& Code);

/** Whether ActorBlueprint(Path, true) would give one, making and writing nothing: an Actor Blueprint at Path, or room
 *  for a new one (McpCheckNewAssetPath); false with Why and Code, so a compiler refuses before its first write. */
bool CanHoldActorBlueprint(const FString& Path, const TCHAR* Role, FString& Why, FString& Code);

/** Whether Author left a compile's recipe in its Blueprint AND on disk: false with Why and Code otherwise, the recipe's
 *  own code, or SAVE_FAILED when it was applied but not saved (the level would run a class the disk does not hold). */
bool AuthoredAndSaved(const McpBlueprintBehaviour::FAuthorResult& Authored, const UBlueprint& Blueprint, FString& Why, FString& Code);

/** The Blueprint one director gets when the call names none: <Root>/<level>/BP_<Name>, Name made a valid asset name;
 *  Nth > 1 gives the Nth choice, <Root>/<level>/BP_<Name>_<Nth>, for when the first already serves another actor. */
FString OwnBlueprintPath(const UWorld& World, const FString& Root, const FString& Name, int32 Nth = 1);

/** What a compile asks of its director. */
struct FDirectorAsk
{
    /** The director's label (the compile's actorName, or its default). */
    FString Name;
    /** The Blueprint the call names; empty for the default (PlanDirector picks one of the director's own). */
    FString GivenPath;
    /** The folder defaults go in (OwnBlueprintPath's Root), e.g. /Game/Fire. */
    FString Root;
    /** Names the director in replies ("fire director"), and the inputs a refusal tells the caller to change. */
    const TCHAR* Role = TEXT("director");
    const TCHAR* PathParam = TEXT("blueprintPath");
    const TCHAR* NameParam = TEXT("actorName");
    /** Whether an actor is a director this compiler placed (its tag or its variables), whatever Blueprint it runs: one of
     *  those answering to Name is this compile's to reuse or replace; any other actor answering to Name refuses. */
    TFunction<bool(const AActor&)> IsKind;
    /** The level the director stands in: its subject's (the engine refuses to save a level whose actor refers to an
     *  actor of another level), so a placed one standing elsewhere is replaced there. Null: a new director goes in the
     *  editor's current level, and a placed one stays where it stands. */
    ULevel* Level = nullptr;
};

/** Where a compile's director comes from: PlanDirector's answer, all judged before the compile writes anything. */
struct FDirectorPlan
{
    FString Name;
    /** The director Blueprint: as given, else the one the placed director runs when it serves that director alone, else
     *  the first OwnBlueprintPath choice that serves no other actor. */
    FString Path;
    /** The placed director answering to Name (this compiler's kind, in a level the caller may see), or null. */
    TWeakObjectPtr<AActor> Existing;
    /** Existing runs another Blueprint than Path, or stands in another level than Level: the level step takes it away
     *  and places one of Path's class in Level instead. */
    bool bReplace = false;
    /** The level the director stands in (FDirectorAsk::Level, else Existing's, else the editor's current level). */
    TWeakObjectPtr<ULevel> Level;
    TFunction<bool(const AActor&)> IsKind;
};

/** Plans a compile's director before its first write: false with Why and Code ACTOR_NAME_TAKEN (an actor that is not
 *  this compiler's director answers to Name, or one the caller may not see does), PATH_NOT_PERMITTED (the level the
 *  director would stand in is outside the caller's paths), BLUEPRINT_IN_USE (Claim, for a given Blueprint), or
 *  CanHoldActorBlueprint's codes. */
bool PlanDirector(UWorld& World, const FDirectorAsk& Ask, FDirectorPlan& Out, FString& Why, FString& Code);

/** The level step's director (call it inside the compile's transaction, after the Blueprint compiled to Class): the
 *  placed one found again by name when it runs Class (a Blueprint compile replaces placed instances) and is not to be
 *  replaced, else a new one of Class labelled Plan.Name in Plan.Level at At, the director it replaces (bReplace) taken
 *  away first. Null when the spawn failed. */
AActor* PlaceDirector(UWorld& World, const FDirectorPlan& Plan, UClass* Class, const FTransform& At);

/** A director Blueprint as it stood before a compile wrote its recipe, so a step of the compile that fails after
 *  Author can put it back (McpPhysicsRecipeBefore.cpp): a refusal then leaves a placed director running what it ran.
 *  A recompile's Author removes the recipe it replaces before writing the new one, and no snapshot brings that back, so
 *  the Blueprint's saved file is copied aside first: PutBack copies it back over what the compile saved and, when the
 *  Blueprint had no unsaved change, reads it back from disk, recipe, graphs and class defaults alike (which clears the
 *  editor's undo history, as any reload does). One that had unsaved changes keeps them, with this compile's own writes
 *  taken out. Nothing is held for a Blueprint not yet on disk: this call made it and no actor runs it yet. */
class FRecipeBefore
{
public:
    explicit FRecipeBefore(UBlueprint* Blueprint);
    /** The snapshot Author takes Before, so Author's own failure undoes the same; null when nothing is held. */
    const McpBlueprintBehaviour::FSnapshot* Snapshot() const { return Held.Get(); }
    /** Puts the Blueprint back; the sentence a refusal adds ("" when nothing was held). It may read the Blueprint back
     *  from disk, which replaces the Blueprint object and its class: read what the reply needs of them first. A refusal's
     *  text is cut at 512 characters, so a caller says what became of the level before this sentence. */
    FString PutBack();

    /** The saved file and its copy aside, deleted with the last holder. */
    struct FSavedFile
    {
        FString File, Aside;
        FMD5Hash Hash;
        // Disarm cleanup on failure. The error must give the user the retained file.
        FString Retain() { FString Path = MoveTemp(Aside); Aside.Reset(); return Path; }
        ~FSavedFile();
    };

private:
    TWeakObjectPtr<UBlueprint> Blueprint;
    TSharedPtr<McpBlueprintBehaviour::FSnapshot> Held;
    TSharedPtr<FSavedFile> Saved;
    FString Path;              // the Blueprint's object path, for the reply
    bool bCleanBefore = false; // no unsaved change: the saved file is all it was
};

/** False with Why and Code BLUEPRINT_IN_USE when Blueprint's class already serves an actor this compile does not own:
 *  a placed instance in any level loaded in World (hidden ones too) that IsOwn turns down, or a saved level that places
 *  one and is not loaded in World (the asset registry's referencers of the Blueprint: a map, or an actor file of one
 *  whose actor the editor does not hold, ActorFileHeld, as in a World Partition region the editor has not loaded or has
 *  just unloaded). Instances and levels the caller may not see are counted, never named. True for a Blueprint not yet
 *  compiled to a class. PathParam is the input the refusal tells the caller to change. */
bool Claim(const UBlueprint& Blueprint, UWorld& World, TFunctionRef<bool(const AActor&)> IsOwn, const TCHAR* Role, FString& Why, FString& Code,
           const TCHAR* PathParam = TEXT("blueprintPath"));

/** Whether the editor holds the actor of Package, a one-file-per-actor package, so the file places no instance beside
 *  the level's own: the package is loaded and holds an actor its level lists (the list Claim's iterator reads), or one
 *  deleted in the editor (its file goes when the level is saved). False for a file whose actor World Partition has
 *  unloaded: ULevel::RemoveLoadedActors takes the actor out of its level's list at once but leaves it valid, its package
 *  loaded, until the garbage collection forced on a later tick (or while anything still refers to it), and until then
 *  the file alone places that actor. */
bool ActorFileHeld(const FString& Package);

/** Whether an actor of World that the editor has not loaded (its World Partition region or data layer is not loaded)
 *  refers to Target and is of the kind IsKind takes by its class and tags. Such an actor is read from the descriptor
 *  World Partition keeps of what was last saved: its class, its tags and the actors it refers to, not which of its
 *  variables refers to them. One whose deletion this editor has not saved yet is not counted. Name gets its label, or
 *  stays empty when the caller may not see its file. False in a level without World Partition, and before 5.4, where
 *  only loaded actors are judged. */
bool UnloadedReferrer(UWorld& World, const AActor& Target, TFunctionRef<bool(const UClass&, const TArray<FName>&)> IsKind, FString& Name);

// A compile's build, kept on both sides of the level's undo step (McpPhysicsDirectorBuild.cpp). The Blueprint, its graph
// and class defaults, is saved before the level's undo step, which an undo cannot take back: undone, the level holds the
// earlier build (its cells, bodies and the director's references) while the class runs the later one. So the recipe
// holds <Prefix>Build, a new id per compile, as a class default no instance overrides, and the level step sets the
// placed director's <Prefix>LevelBuild (class default empty) to it. Before each construction script (a recompile, a
// move in the editor, the level opened again) the engine sets a variable that is not editable per placed copy back to
// the class's and keeps one that is (AActor::ResetPropertiesForConstruction): <Prefix>Build is the first kind, so it
// always follows the class, and <Prefix>LevelBuild the second, so it always stays the level's. When Play begins the
// director runs only when the two agree; else it prints why and turns its tick off, so it never runs one build against
// another's level.

/** Adds <Prefix>Build (this compile's new id) and <Prefix>LevelBuild (empty) to a recipe's variables. */
void AddBuildVariables(TArray<TSharedPtr<FJsonValue>>& Variables, const TCHAR* Prefix, const FString& Category);

/** BeginPlay's check, written where W's flow stands (first, before anything the director does when Play begins): the
 *  flow goes on when the level holds the class's build; else Message is printed and the director's tick turned off. */
void AddBuildCheck(McpRecipeSteps::FWriter& W, const TCHAR* Prefix, const FString& Message);

/** Sets the placed Director's <Prefix>LevelBuild to its class's <Prefix>Build: inside the level's undo step, after
 *  Director->Modify(), so an undo puts back the build the level held before. */
void StampLevelBuild(AActor& Director, const TCHAR* Prefix);

/** Whether the level holds the build Director's class was compiled for: true for a class with no <Prefix>Build (a recipe
 *  written before the check). False with Why otherwise, for a read that proves what the director runs. */
bool LevelHoldsBuild(const AActor& Director, const TCHAR* Prefix, FString& Why);

/** The build the level holds for the placed Director (its <Prefix>LevelBuild; empty for a recipe written before it), so
 *  a proof that ran off the game thread can tell the compile it read from another made since. */
FString LevelBuild(const AActor& Director, const TCHAR* Prefix);

/** The placed actor of Class whose label (or object name) is Name, in a level the caller may see; null when none. */
AActor* Placed(UWorld& World, UClass* Class, const FString& Name);

/** A placed actor a latent reply finds again: by its weak pointer, else (a Blueprint compile replaced it meanwhile) by
 *  its class and label as the caller may see it (Placed), and only in the world it was placed in, so a namesake in a
 *  level opened since is never taken for it. */
struct FPlacedAgain
{
    explicit FPlacedAgain(AActor* Actor);
    /** The actor in Now, the editor's world as the reply runs; null when it left the level, or Now is another world. */
    AActor* Find(UWorld* Now) const;

    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<AActor> Weak;
    TWeakObjectPtr<UClass> Class;
    FString Label;
};

/** The placed director a read means: the one named, else the only one of Class the caller may see (hidden sublevels
 *  included). Null with Why and Code ACTOR_NOT_FOUND (none), or AMBIGUOUS_DIRECTOR (more than one and no name: the
 *  labels are listed). */
AActor* Find(UWorld& World, UClass* Class, const FString& Name, const TCHAR* Role, FString& Why, FString& Code);
} // namespace McpPhysicsDirector
