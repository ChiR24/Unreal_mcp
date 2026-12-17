// Copyright (c) 2025 EngineWire Contributors
//
// What compile_fire_spread will write, settled before it writes anything (McpFireDirector.h): the director
// (McpPhysicsDirector::PlanDirector: a fire director already placed under actorName is reused when it runs the
// Blueprint, replaced when it runs another; any other actor under the name is refused), its cells' label, and the
// look's home. Every check that can refuse is made here, so the compile refuses before its first write: the timeScale,
// the names, the caller's paths, and room for every asset (one of the same kind there, or none).

#include "Fire/McpFireDirector.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

namespace McpFire
{
namespace
{
const TCHAR* const FireClockPrefix = TEXT("MPC_Fire_");

/** The clock collection the placed director Existing holds, or null. */
const UObject* FirePlacedClock(const AActor* Existing)
{
    const FObjectPropertyBase* Slot = Existing ? CastField<FObjectPropertyBase>(Existing->GetClass()->FindPropertyByName(Vars::Clock)) : nullptr;
    return Slot ? Slot->GetObjectPropertyValue_InContainer(Existing) : nullptr;
}

/** Whether Clock is held by no fire director but Mine: none other in World's loaded levels (hidden ones too), and no
 *  saved level not loaded here references it (the asset registry's referencers: a map, or an actor file of one whose
 *  actor is not loaded). The material that reads it is no level, and does not count. */
bool FireClockServesOnly(const UObject& Clock, UWorld& World, const AActor& Mine)
{
    for (TActorIterator<AActor> It(&World, AActor::StaticClass(), EActorIteratorFlags::SkipPendingKill); It; ++It)
    {
        if (*It != &Mine && IsFireDirector(**It) && FirePlacedClock(*It) == &Clock)
        {
            return false;
        }
    }
    TArray<FString> Loaded;
    for (const ULevel* Level : World.GetLevels())
    {
        Loaded.Add(Level ? Level->GetOutermost()->GetName() : FString());
    }
    TArray<FAssetIdentifier> Refs;
    FAssetRegistryModule::GetRegistry().GetReferencers(FAssetIdentifier(Clock.GetOutermost()->GetFName()), Refs, UE::AssetRegistry::EDependencyCategory::Package);
    for (const FAssetIdentifier& Ref : Refs)
    {
        const FString Package = Ref.PackageName.ToString();
        const bool bActorFile = Package.Contains(TEXT("/__ExternalActors__/"));
        FString File;
        const bool bMap = !bActorFile && FPackageName::DoesPackageExist(Package, &File) && File.EndsWith(FPackageName::GetMapPackageExtension());
        const bool bHere = Loaded.Contains(Package) || (bActorFile && FindPackage(nullptr, *Package) != nullptr);
        if ((bMap || bActorFile) && !bHere)
        {
            return false;
        }
    }
    return true;
}

/** The look's home: in fireFolder, named after the cells; else, for a director compiled again in place, where its fire
 *  keeps its clock when that clock serves this director alone (the material beside it, as the two were made); else
 *  beside the director Blueprint and named after it (BP_<x> gives <x>_Cells), so each director's look is its own as its
 *  Blueprint is. A director that is replaced (a level saved as a copy, a changed blueprintPath) gets a look of its own:
 *  the one it held may serve another level. */
FLookHome FireLookHome(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const FCompilePlan& Plan)
{
    FLookHome Home;
    Home.Folder = GetJsonStringField(Payload, TEXT("fireFolder"));
    FString Key = Plan.Cells;
    const AActor* Kept = Home.Folder.IsEmpty() && !Plan.Director.bReplace ? Plan.Director.Existing.Get() : nullptr;
    const UObject* Clock = FirePlacedClock(Kept);
    if (Clock && Clock->GetName().StartsWith(FireClockPrefix) && McpCapabilityPrincipal::ActiveRequestPermitsObject(Clock) && FireClockServesOnly(*Clock, World, *Kept))
    {
        Home.Folder = FPackageName::GetLongPackagePath(Clock->GetOutermost()->GetName());
        Home.Clock = Clock->GetName();
        Home.Material = MaterialAssetName(Home.Clock.RightChop(FCString::Strlen(FireClockPrefix)));
        return Home;
    }
    if (Home.Folder.IsEmpty())
    {
        const FString Blueprint = FPackageName::ObjectPathToPackageName(Plan.Director.Path);
        Key = FPackageName::GetShortName(Blueprint);
        Key.RemoveFromStart(TEXT("BP_"));
        Key += TEXT("_Cells");
        Home.Folder = FPackageName::GetLongPackagePath(Blueprint);
    }
    Home.Clock = ClockAssetName(Key);
    Home.Material = MaterialAssetName(Key);
    return Home;
}

/** Whether the look may have its asset of Kind at Folder/Name: inside the caller's paths, and that kind of asset there
 *  already (written again, or kept) or room for a new one (McpCheckNewAssetPath: ENGINE_CONTENT, INVALID_PATH, and
 *  ASSET_ALREADY_EXISTS for another kind of asset there). Nothing is loaded that is not on disk or in memory. */
bool FireLookRoom(const FString& Folder, const FString& Name, const UClass* Kind, FString& Why, FString& Code)
{
    const FString Package = Folder / Name;
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Package))
    {
        Why = FString::Printf(TEXT("%s lies outside the paths this caller may write; nothing was written."), *Package), Code = TEXT("PATH_NOT_PERMITTED");
        return false;
    }
    if (FPackageName::IsValidLongPackageName(Package))
    {
        const FString AssetPath = Package + TEXT(".") + Name;
        const UObject* There = FPackageName::DoesPackageExist(Package) ? LoadObject<UObject>(nullptr, *AssetPath, nullptr, LOAD_NoWarn | LOAD_Quiet) : FindObject<UObject>(nullptr, *AssetPath);
        if (There && There->IsA(Kind))
        {
            return true;
        }
    }
    return McpCheckNewAssetPath(Package, Why, Code);
}

/** Whether Cells is free for this fire's cells: no actor answers to it, or this fire's cells actor does. Any other (or
 *  one the caller may not see) refuses ACTOR_NAME_TAKEN: a second actor under the label would leave every later call by
 *  it picking one of the two. */
bool FireCellsFree(UWorld& World, const FString& Cells, FString& Why, FString& Code)
{
    const AActor* Taken = McpActorAnsweringTo(&World, Cells);
    if (!Taken || (McpCapabilityPrincipal::ActiveRequestPermitsObject(Taken) && IsFireCells(*Taken)))
    {
        return true;
    }
    Why = FString::Printf(TEXT("%s. The fire's cells are labelled after the director (<actorName>_Cells)."), *McpActorNameTakenMessage(Cells, *Taken));
    Code = TEXT("ACTOR_NAME_TAKEN");
    return false;
}
} // namespace

bool IsFireDirector(const AActor& Actor)
{
    const UClass* Class = Actor.GetClass();
    return Class->FindPropertyByName(Vars::Cells) != nullptr && Class->FindPropertyByName(Vars::TimeScale) != nullptr;
}

bool IsFireCells(const AActor& Actor) { return Actor.Tags.Contains(FName(Tag)) && !IsFireDirector(Actor); }

bool PlanCompile(UWorld& World, const TSharedPtr<FJsonObject>& Payload, FCompilePlan& Out, FString& Why, FString& Code)
{
    Out = FCompilePlan();
    Out.Level = World.GetOutermost()->GetName();
    const double TimeScale = GetJsonNumberField(Payload, TEXT("timeScale"), 1.0);
    if (!(TimeScale > 0.0) || !FMath::IsFinite(TimeScale))
    {
        // the game divides by it: the editor's preview, the director's clock and the Play test's early check
        Why = FString::Printf(TEXT("timeScale must be above 0 (fire minutes per game second), not %g; nothing was written."), TimeScale), Code = TEXT("INVALID_ARGUMENT");
        return false;
    }
    McpPhysicsDirector::FDirectorAsk Ask;
    Ask.Name = GetJsonStringField(Payload, TEXT("actorName"));
    Ask.Name = Ask.Name.IsEmpty() ? FString(TEXT("FireDirector")) : Ask.Name;
    Ask.GivenPath = GetJsonStringField(Payload, TEXT("blueprintPath"));
    Ask.Root = TEXT("/Game/Fire");
    Ask.Role = TEXT("fire director");
    Ask.IsKind = [](const AActor& Each) { return IsFireDirector(Each); };
    if (!McpPhysicsDirector::PlanDirector(World, Ask, Out.Director, Why, Code))
    {
        return false;
    }
    const FString Blueprint = FPackageName::ObjectPathToPackageName(Out.Director.Path);
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Blueprint))
    {
        Why = FString::Printf(TEXT("%s lies outside the paths this caller may write; nothing was written."), *Blueprint), Code = TEXT("PATH_NOT_PERMITTED");
        return false;
    }
    Out.Cells = Ask.Name + TEXT("_Cells");
    if (!FireCellsFree(World, Out.Cells, Why, Code))
    {
        return false;
    }
    Out.Look = FireLookHome(World, Payload, Out);
    return FireLookRoom(Out.Look.Folder, Out.Look.Clock, UMaterialParameterCollection::StaticClass(), Why, Code) &&
           FireLookRoom(Out.Look.Folder, Out.Look.Material, UMaterial::StaticClass(), Why, Code);
}
} // namespace McpFire
