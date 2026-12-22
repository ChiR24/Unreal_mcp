#pragma once

#include "CoreMinimal.h"

struct FAssetData;
class FJsonObject;
class UBlueprint;

namespace McpBPSlice
{
/**
 * The Blueprints a slice reads. A node names a member by the class it is declared on, so only a Blueprint that refers to
 * that class's Blueprint or to a child of it (a child refers to its parent) can set, read or call the member. The asset
 * registry knows which do without loading any: those are loaded, and the ones already open are read too, as they may
 * hold nodes not saved yet. Loading every Blueprint under /Game took 18 s to find four nodes, and in a project of more
 * than maxBlueprints the ones that mattered could be among those left out.
 */
class FScope
{
public:
    /** The Blueprints under Folder the caller may see, at most Cap of them loaded for the reading. */
    FScope(const FString& Folder, int32 Cap);

    /** Blueprints and no others, whichever Blueprint is asked about. */
    explicit FScope(const TArray<UBlueprint*>& Blueprints);

    /** Owner, then the Blueprints that can name a member declared on it. Can load assets. */
    TArray<UBlueprint*> Of(UBlueprint* Owner);

    /** How many Blueprints were read so far, and how many more Cap left out. */
    int32 NumRead() const { return Read.Num(); }
    int32 NumSkipped() const { return Skipped.Num(); }

    /** scope, blueprintsRead and truncated of a slice's reply, and the sentence that says some were left out (or none). */
    void Describe(const FString& Folder, FJsonObject& Result) const;
    FString LeftOut() const;

private:
    UBlueprint* Load(const FAssetData& Asset);

    TMap<FName, TArray<UBlueprint*>> ByOwner; // by the owner's package
    TArray<FAssetData> Listed;                // the Blueprints under the folder
    TSet<FName> Read, Skipped, Loaded;        // packages: read, left out by Cap, and loaded for the reading
    TArray<UBlueprint*> Fixed;
    int32 MostLoaded = 0;
    bool bFixed = false;
};
} // namespace McpBPSlice
