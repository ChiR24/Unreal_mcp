#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "EngineUtils.h"
#include "Algo/Count.h"
#include "Engine/Level.h"

#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Components/ActorComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

static AActor* McpUniqueActor(UWorld* World, const FString& Target, bool bExactMatchOnly, bool& bAmbiguous)
{
    if (!World || Target.IsEmpty())
    {
        return nullptr;
    }

    // Every actor's path and name were written out as text to be compared, at each lookup, and a script makes one a step. A
    // name is compared as the engine keeps it, and a path, which holds a : (Map.Map:PersistentLevel.Door), written out for a path.
    const bool bPath = Target.Contains(TEXT(":"));
    const FName Name = Target.Len() < NAME_SIZE ? FName(*Target, FNAME_Find) : FName();
    AActor* Exact = nullptr;
    TArray<AActor*> FuzzyMatches;
    // In the editor a hidden sublevel is still loaded and its actors still exist (manage_level unload hides it, and
    // move_actors_to_level can move actors into it): the default iterator skips levels that are not visible, so an
    // actor just moved there was "no actor". A game world keeps the default: a level not yet visible is not in play.
    const EActorIteratorFlags Flags = World->WorldType == EWorldType::Editor ? EActorIteratorFlags::SkipPendingKill
                                                                            : EActorIteratorFlags::OnlyActiveLevels | EActorIteratorFlags::SkipPendingKill;
    for (TActorIterator<AActor> It(World, AActor::StaticClass(), Flags); It; ++It)
    {
        AActor* Actor = *It;
        // A label names an actor in any level; a path-restricted caller finds only those in a level inside its prefixes.
        if (!Actor || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor))
        {
            continue;
        }

        if (bPath && Actor->GetPathName().Equals(Target, ESearchCase::IgnoreCase)) return Actor;
        if (Target.StartsWith(TEXT("/"))) continue;
        if (Actor->GetFName() == Name || Actor->GetActorLabel().Equals(Target, ESearchCase::IgnoreCase))
        {
            if (Exact) { bAmbiguous = true; return nullptr; }
            Exact = Actor;
        }
        if (!bExactMatchOnly && Actor->GetActorLabel().Contains(Target, ESearchCase::IgnoreCase))
        {
            FuzzyMatches.Add(Actor);
        }
    }

    return Exact ? Exact : FuzzyMatches.Num() == 1 ? FuzzyMatches[0] : nullptr;
}

AActor* FindActorByNameInWorldForMcp(UWorld* World, const FString& Target, bool bExactMatchOnly)
{
    bool bAmbiguous = false;
    return McpUniqueActor(World, Target, bExactMatchOnly, bAmbiguous);
}

namespace McpHandlerUtils
{

int32 CountValidActors(const ULevel* Level)
{
    return Level ? static_cast<int32>(Algo::CountIf(Level->Actors, [](const AActor* Actor) { return IsValid(Actor); })) : 0;
}

AActor* FindActorByName(const FString& ActorName)
{
    UWorld* World = GetPlayOrEditorWorld();
    bool bAmbiguous = false;
    if (AActor* Actor = McpUniqueActor(World, ActorName, true, bAmbiguous))
    {
        return Actor;
    }
    // While PIE runs, PlayerPawn, PlayerController, GameMode ... name the running game's actors by role, as control_actor
    // takes them: raycast_world ignoreActors refused PlayerPawn.
    return bAmbiguous ? nullptr : Cast<AActor>(ResolveRuntimeRole(ActorName));
}

void AddMeshAssetFields(const UActorComponent* Component, const TSharedPtr<FJsonObject>& Entry)
{
    if (const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Component))
    {
        Entry->SetStringField(TEXT("staticMesh"), Mesh->GetStaticMesh() ? Mesh->GetStaticMesh()->GetPathName() : TEXT(""));
    }
    if (const UMeshComponent* MeshComponent = Cast<UMeshComponent>(Component))
    {
        TArray<TSharedPtr<FJsonValue>> Materials;
        for (UMaterialInterface* Material : MeshComponent->GetMaterials())
        {
            Materials.Add(MakeShared<FJsonValueString>(Material ? Material->GetPathName() : TEXT("")));
        }
        Entry->SetArrayField(TEXT("materials"), Materials);
    }
}
}
