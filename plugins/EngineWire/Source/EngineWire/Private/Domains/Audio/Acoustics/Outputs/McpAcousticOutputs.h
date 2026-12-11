// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class UWorld;

// What compile_acoustics and bake_impulse_response write, owned and put back. Each output carries its owner (the
// compiler's tag with its prefix, and the map it compiled) in its package metadata: a rerun in that map takes its own
// outputs back, and an asset of the same kind at that path made by hand or by another map's compile is refused
// (ASSET_EXISTS), never overwritten. Every output's state is kept before its first change, so a failure at any later
// step (a save, a volume that cannot be placed) puts each back as it was, saved again where the call had saved it,
// and deletes each the call made.
namespace McpAcousticOutputs
{
/** The owner a compile writes into its outputs: Tag (compiler and prefix) in the map World holds. */
FString OwnerOf(const FString& Tag, const UWorld& World);

/** The payload's folder, or when it names none Base/<the map's name>, so two maps' default outputs never share a path. */
FString FolderFor(const TSharedPtr<FJsonObject>& Payload, const FString& Base, const UWorld& World);

class FOutputs
{
public:
    explicit FOutputs(const FString& InOwner) : Owner(InOwner) {}
    ~FOutputs();
    FOutputs(const FOutputs&) = delete;
    FOutputs& operator=(const FOutputs&) = delete;

    /** Whether Folder/Name may be written as a Kind: McpCheckOwnOutputPath (engine content, the caller's paths, a name
     *  the engine stops on, another kind there), and an asset of that kind already there must be this owner's
     *  (ASSET_EXISTS) and hold no unsaved changes (DIRTY_PACKAGES). Asked of every output before anything changes. */
    bool Check(const FString& Folder, const FString& Name, UClass* Kind, FString& OutError, FString& OutCode) const;

    /** The output once Check allows it: this owner's earlier one, its state kept first, or a new one marked as this
     *  owner's; null with OutError and OutCode when it may not be written. */
    UObject* Take(const FString& Folder, const FString& Name, UClass* Kind, FString& OutError, FString& OutCode);
    template <typename T>
    T* Take(const FString& Folder, const FString& Name, FString& OutError, FString& OutCode)
    {
        return Cast<T>(Take(Folder, Name, T::StaticClass(), OutError, OutCode));
    }

    /** Every output saved in the order it was taken; false at the first that could not be, with OutError naming it. */
    bool Save(FString& OutError);

    /** The call's writes stand: nothing is put back after this. */
    void Keep() { bKept = true; }

    /** Every output put back (an earlier one to its state before this call, saved again when this call saved it; a new
     *  one deleted), once. What could not be is said in the text it returns, which starts with a space; otherwise it
     *  says that every output is as it was. */
    FString Restore();

    /** The outputs taken, in order. */
    TArray<UObject*> Assets() const;

private:
    struct FKept
    {
        TWeakObjectPtr<UObject> Asset;
        FString Path;
        TArray<uint8> Before;   // its state before this call, when it was there
        bool bCreated = false;  // made by this call
        bool bSaved = false;    // saved by this call
    };
    FString Owner;
    TArray<FKept> Kept;
    bool bKept = false, bRestored = false;
};
} // namespace McpAcousticOutputs
