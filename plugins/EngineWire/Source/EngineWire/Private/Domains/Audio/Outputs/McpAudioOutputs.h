// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class UObject;
class UWorld;

// What the audio compilers write (compile_acoustics, bake_impulse_response, compile_soundscape, compile_sweeteners,
// compile_impact_sound, compile_adaptive_music), owned and put back. Each output carries its owner (the compiler, with
// its prefix and the map it compiled where its outputs belong to one) in its package metadata: a rerun takes its own
// outputs back, and an asset of the same kind at that path made by hand or by another owner is refused (ASSET_EXISTS),
// never overwritten. Every output's whole state (and its package metadata) is kept before its first change, so a failure
// at any later step (a write, a proof, a save, an actor that cannot be placed) puts each back from that state, whatever
// undo holds (inside a caller's open transaction, or with undo off), saved again where the call had saved it, and
// deletes each it made.
namespace McpAudioOutputs
{
/** The owner a compile writes into its outputs: Tag (compiler and prefix) for the map (or asset) Source belongs to, by its
 *  package; a map not saved yet (/Temp/Untitled_N, a name a later editor run gives another new map) by this editor run
 *  too, so a later run's new map never takes its outputs for its own. */
FString OwnerOf(const FString& Tag, const UObject& Source);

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
     *  (ASSET_EXISTS) and hold no unsaved changes (UNSAVED_CHANGES: putting it back could not restore them). Asked of
     *  every output before anything changes. */
    bool Check(const FString& Folder, const FString& Name, UClass* Kind, FString& OutError, FString& OutCode) const;

    /** The output once Check allows it: this owner's earlier one, its state and its package metadata kept first (and
     *  Modify'd, so an open step records it too), or a new one marked as this owner's; null with OutError and OutCode
     *  when it may not be written (Check's codes, PACKAGE_ERROR or CREATE_FAILED when it cannot be made). */
    UObject* Take(const FString& Folder, const FString& Name, UClass* Kind, FString& OutError, FString& OutCode);
    template <typename T>
    T* Take(const FString& Folder, const FString& Name, FString& OutError, FString& OutCode)
    {
        return Cast<T>(Take(Folder, Name, T::StaticClass(), OutError, OutCode));
    }

    /** Whether Asset is an output this call made (its document is still to be set up). */
    bool Created(const UObject& Asset) const;

    /** Does Work, which writes into Asset, and gives back its answer. What goes into an output this call made is no part of
     *  an open undo step, as making it and saving it are not: undo would leave a dead object over the file that stays,
     *  which the next compile could not load, and the engine stops the editor on a MetaSound that is no asset any more.
     *  An earlier output is recorded as ever. */
    bool Write(const UObject& Asset, TFunctionRef<bool()> Work) const;

    /** Every output saved in the order it was taken; false at the first that could not be, with OutError naming it. */
    bool Save(FString& OutError);

    /** The call's writes stand: nothing is put back after this. */
    void Keep() { bKept = true; }

    /** Every output put back (an earlier one to its state and package metadata before this call, as an undo would
     *  (PostEditUndo; a MetaSound registered again, so it plays what it holds), saved again when this call saved it; a
     *  new one deleted), once.
     *  What could not be is said in the text it returns, which starts with a space; otherwise it says that every output
     *  is as it was. */
    FString Restore();

    /** The outputs taken, in order. */
    TArray<UObject*> Assets() const;

private:
    struct FKept
    {
        TWeakObjectPtr<UObject> Asset;
        FString Path;
        TArray<uint8> Before;   // its state before this call, when it was there
        TMap<FName, FString> Meta; // and its package metadata then (a score's kept timing), which Before does not hold
        bool bCreated = false;  // made by this call
        bool bSaved = false;    // saved by this call
    };
    FString Owner;
    TArray<FKept> Kept;
    bool bKept = false, bRestored = false;
};
} // namespace McpAudioOutputs
