// Copyright (c) 2025 EngineWire Contributors
//
// Where a Physics compile's director comes from (McpPhysicsDirector.h): the Blueprint it runs, the placed actor reused
// or replaced, and the level it stands in; and the directors World Partition has not loaded that refer to an actor a
// compile moves.

#include "McpPhysicsDirector.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "UObject/Package.h"
#include "WorldPartition/WorldPartition.h"
#if MCP_HAS_WP_ACTOR_DESC_INSTANCE
#include "WorldPartition/WorldPartitionActorDescInstance.h"
#include "WorldPartition/WorldPartitionHelpers.h"
#endif

namespace McpPhysicsDirector
{
namespace
{
/** How many OwnBlueprintPath choices a default tries before it asks the caller to name a Blueprint. */
constexpr int32 DefaultChoices = 32;

/** Whether Blueprint serves no placed or saved actor but Mine (Claim, its refusal dropped). */
bool ServesOnly(const UBlueprint& Blueprint, UWorld& World, const AActor* Mine)
{
    FString Why, Code;
    return Claim(Blueprint, World, [Mine](const AActor& Each) { return &Each == Mine; }, TEXT("director"), Why, Code);
}

/** The default Blueprint: the one Mine runs when it serves Mine alone, else the first OwnBlueprintPath choice that is
 *  free (nothing there) or serves no other actor. Something other than an Actor Blueprint at a choice moves on to the
 *  next; a choice the caller may not write refuses, since every later one lies in the same folder. */
bool DefaultPath(UWorld& World, const FDirectorAsk& Ask, AActor* Mine, FString& Out, FString& Why, FString& Code)
{
    if (UBlueprint* Running = Mine ? UBlueprint::GetBlueprintFromClass(Mine->GetClass()) : nullptr)
    {
        FString Ignored, IgnoredCode;
        if (ServesOnly(*Running, World, Mine) && CanHoldActorBlueprint(Running->GetPathName(), Ask.Role, Ignored, IgnoredCode))
        {
            Out = Running->GetPathName();
            return true;
        }
    }
    for (int32 Nth = 1; Nth <= DefaultChoices; ++Nth)
    {
        const FString Choice = OwnBlueprintPath(World, Ask.Root, Ask.Name, Nth);
        FString Missing, MissingCode;
        if (const UBlueprint* There = ActorBlueprint(Choice, false, Ask.Role, Missing, MissingCode))
        {
            if (ServesOnly(*There, World, Mine))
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
        if (!CanHoldActorBlueprint(Choice, Ask.Role, Why, Code))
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
    Why = FString::Printf(TEXT("The first %d Blueprints made for %s under %s serve other actors: give the %s one (%s)."), DefaultChoices, *Ask.Name, *Ask.Root,
                          Ask.Role, Ask.PathParam);
    Code = TEXT("BLUEPRINT_IN_USE");
    return false;
}

#if MCP_HAS_WP_ACTOR_DESC_INSTANCE
/** Whether Desc's actor is loaded where the level's own checks see it: in its level's actors. One World Partition
 *  unloaded stays in memory, out of the level, until the next garbage collection. */
bool DirInLevel(const FWorldPartitionActorDescInstance& Desc)
{
    AActor* Actor = FindObject<AActor>(nullptr, *Desc.GetActorSoftPath().ToString());
    const ULevel* Level = IsValid(Actor) ? Actor->GetLevel() : nullptr;
    return Level && Level->Actors.Contains(Actor);
}

/** Whether the editor changed Desc's actor file and has not saved it, the actor not in its level: deleted, as World
 *  Partition keeps every dirtied actor loaded. Its descriptor is only dropped when the deletion is saved. */
bool DirDeletedUnsaved(const FWorldPartitionActorDescInstance& Desc)
{
    const UPackage* Package = FindPackage(nullptr, *Desc.GetActorPackage().ToString());
    return Package && Package->IsDirty();
}
#endif
} // namespace

bool UnloadedReferrer(UWorld& World, const AActor& Target, TFunctionRef<bool(const UClass&, const TArray<FName>&)> IsKind, FString& Name)
{
    Name.Reset();
#if MCP_HAS_WP_ACTOR_DESC_INSTANCE
    struct FReferrer
    {
        FTopLevelAssetPath Base;
        UClass* Native = nullptr;
        TArray<FName> Tags;
        FString Package, Label;
    };
    UWorldPartition* Partition = World.GetWorldPartition();
    const FGuid Guid = Target.GetActorGuid();
    TArray<FReferrer> Referrers;
    if (Partition && Guid.IsValid())
    {
        FWorldPartitionHelpers::ForEachActorDescInstance(Partition, [&Referrers, &Guid](const FWorldPartitionActorDescInstance* Desc) {
            if (Desc->GetReferences().Contains(Guid) && !DirInLevel(*Desc) && !DirDeletedUnsaved(*Desc))
            {
                const FName Label = Desc->GetActorLabel();
                Referrers.Add({Desc->GetBaseClass(), Desc->GetActorNativeClass(), Desc->GetTags(), Desc->GetActorPackage().ToString(),
                               Label.IsNone() ? Desc->GetActorName().ToString() : Label.ToString()});
            }
            return true;
        });
    }
    // classes are loaded once the walk is done, from copies: a load must not run while the descriptors are walked
    for (const FReferrer& Each : Referrers)
    {
        // a director runs a Blueprint: the base class names it, the native class only says AActor
        const UClass* Class = Each.Base.IsValid() ? LoadObject<UClass>(nullptr, *Each.Base.ToString()) : Each.Native;
        if (Class && IsKind(*Class, Each.Tags))
        {
            Name = McpCapabilityPrincipal::ActiveRequestPermitsPath(Each.Package) ? Each.Label : FString();
            return true;
        }
    }
#endif
    return false;
}

bool PlanDirector(UWorld& World, const FDirectorAsk& Ask, FDirectorPlan& Out, FString& Why, FString& Code)
{
    Out = FDirectorPlan();
    Out.Name = Ask.Name;
    Out.IsKind = Ask.IsKind;
    AActor* Mine = McpActorAnsweringTo(&World, Ask.Name);
    if (Mine && (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Mine) || !Ask.IsKind || !Ask.IsKind(*Mine)))
    {
        // a second actor under the name would leave every later call by it picking one of the two
        Why = FString::Printf(TEXT("%s. Give the %s another name (%s)."), *McpActorNameTakenMessage(Ask.Name, *Mine), Ask.Role, Ask.NameParam);
        Code = TEXT("ACTOR_NAME_TAKEN");
        return false;
    }
    Out.Path = Ask.GivenPath;
    if (Out.Path.IsEmpty() && !DefaultPath(World, Ask, Mine, Out.Path, Why, Code))
    {
        return false;
    }
    if (!CanHoldActorBlueprint(Out.Path, Ask.Role, Why, Code))
    {
        return false;
    }
    FString Missing, MissingCode;
    const UBlueprint* At = ActorBlueprint(Out.Path, false, Ask.Role, Missing, MissingCode);
    if (At && !Claim(*At, World, [Mine](const AActor& Each) { return &Each == Mine; }, Ask.Role, Why, Code, Ask.PathParam))
    {
        return false;
    }
    Out.Existing = Mine;
    // the level asked for (the subject's: the engine refuses to save a level whose actor refers to an actor of another
    // level), else where the placed director stands, else the editor's current level
    ULevel* Level = Ask.Level ? Ask.Level : Mine ? Mine->GetLevel() : World.GetCurrentLevel();
    // a placed director running another Blueprint, or standing in another level, is replaced in that level
    Out.bReplace = Mine && (!At || !At->GeneratedClass || !Mine->IsA(At->GeneratedClass) || Mine->GetLevel() != Level);
    if (!Level || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Level))
    {
        Why = FString::Printf(TEXT("The level the %s would be placed in is outside this caller's paths. Nothing was changed."), Ask.Role);
        Code = TEXT("PATH_NOT_PERMITTED");
        return false;
    }
    Out.Level = Level;
    return true;
}

AActor* PlaceDirector(UWorld& World, const FDirectorPlan& Plan, UClass* Class, const FTransform& At)
{
    if (!Class)
    {
        return nullptr;
    }
    // found again by name when it runs Class (a Blueprint compile replaces placed instances), unless it is replaced
    // because it stands in another level than the plan's
    AActor* Again = Placed(World, Class, Plan.Name);
    if (Again && (!Plan.bReplace || Again->GetLevel() == Plan.Level.Get()))
    {
        return Again;
    }
    if (Plan.bReplace)
    {
        // found again by name too: the Blueprint compile may have replaced it as well
        AActor* Old = McpActorAnsweringTo(&World, Plan.Name);
        if (Old && Plan.IsKind && Plan.IsKind(*Old))
        {
            Old->Modify();
            World.EditorDestroyActor(Old, true);
        }
    }
    ULevel* Level = Plan.Level.Get() ? Plan.Level.Get() : World.GetCurrentLevel();
    if (!Level)
    {
        return nullptr;
    }
    FActorSpawnParameters Params;
    Params.OverrideLevel = Level;
    Params.ObjectFlags |= RF_Transactional;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    Level->Modify();
    AActor* Made = World.SpawnActor(Class, &At, Params);
    if (Made)
    {
        Made->SetActorLabel(Plan.Name);
    }
    return Made;
}
} // namespace McpPhysicsDirector
