#pragma once

#include "Core/Compatibility/McpVersionCompatibility.h"

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileError.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/McpOwnTransaction.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "PackageTools.h"
#include "EngineWireSubsystem.h"
#include "Safety/McpSafeOperations.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpGASHandlers
{
struct FGASRequestContext
{
    UEngineWireSubsystem* Subsystem;
    FString RequestId;
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket;
    TSharedPtr<FJsonObject> Payload;
    FString Name;
    FString Path;
    FString BlueprintPath;
    FString AssetPath;
    // Whether blueprintPath's Blueprint had no unsaved changes when LoadGASBlueprintCDO loaded it (1), had some (0), or
    // was not loaded through it (-1): a refused edit puts a clean one back from disk.
    mutable int8 BlueprintCleanBefore = -1;
};

// False after replying INVALID_ARGUMENT "Missing blueprintPath." when the request named no Blueprint.
inline bool RequireGASBlueprintPath(const FGASRequestContext& Context)
{
    if (!Context.BlueprintPath.IsEmpty())
    {
        return true;
    }
    Context.Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId, TEXT("Missing blueprintPath."), TEXT("INVALID_ARGUMENT"));
    return false;
}

// blueprintPath's Blueprint and its CDO as T; replies NOT_FOUND or INVALID_TYPE ("Not a <TypeLabel>
// blueprint") itself and returns null on either.
template <typename T>
T* LoadGASBlueprintCDO(const FGASRequestContext& Context, UBlueprint*& OutBlueprint, const TCHAR* TypeLabel)
{
    OutBlueprint = LoadObject<UBlueprint>(nullptr, *Context.BlueprintPath);
    if (!OutBlueprint || !OutBlueprint->GeneratedClass)
    {
        Context.Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId,
            FString::Printf(TEXT("Blueprint not found: %s"), *Context.BlueprintPath), TEXT("NOT_FOUND"));
        return nullptr;
    }
    Context.BlueprintCleanBefore = OutBlueprint->GetPackage()->IsDirty() ? 0 : 1;
    T* CDO = Cast<T>(OutBlueprint->GeneratedClass->GetDefaultObject());
    if (!CDO)
    {
        Context.Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId,
            FString::Printf(TEXT("Not a %s blueprint"), TypeLabel), TEXT("INVALID_TYPE"));
    }
    return CDO;
}

// " (the Blueprint failed to compile - ...)" when it did not; empty when it did. Suffix for a refusal.
inline const TCHAR* GASCompileFailureNote(bool bCompiled)
{
    return bCompiled ? TEXT("") : TEXT(" (the Blueprint failed to compile - it may have unrelated graph errors)");
}

// Saves a change already verified on the compiled class; on failure replies SAVE_FAILED ("<What> verified
// on the compiled class but the asset could NOT be written ...") and returns false.
inline bool SaveVerifiedGASBlueprint(const FGASRequestContext& Context, UBlueprint* Blueprint, const TCHAR* What)
{
    if (McpSafeOperations::McpSafeAssetSave(Blueprint))
    {
        return true;
    }
    Context.Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId,
        FString::Printf(TEXT("%s verified on the compiled class but the asset could NOT be written to disk (file may be read-only or held by source control). The change exists only in this editor session."), What),
        TEXT("SAVE_FAILED"));
    return false;
}

// A CDO or component-template edit is lost on editor restart unless the Blueprint is compiled and saved.
// IsPersisted, run after the compile, checks the edit on the recompiled class (compiling reinstances the default
// object, so a value written on the old one is measured, not assumed). Replies COMPILE_FAILED, EDIT_NOT_APPLIED or
// SAVE_FAILED and returns false when a step fails; nothing is saved before the check passes. Revert, when given, writes
// the value the edit replaced back onto the (recompiled) default object, true when it could.
inline bool CommitGASBlueprintEdit(const FGASRequestContext& Context, UBlueprint* Blueprint, const TCHAR* What,
                                   TFunctionRef<bool()> IsPersisted = [] { return true; },
                                   TFunctionRef<bool()> Revert = [] { return false; })
{
    FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
    // A refused edit stayed in the Blueprint, unsaved, with no undo step. One that had no other unsaved change is read
    // back from disk, so the refusal leaves it as it was. One that had some keeps them; its edit is taken back out by
    // Revert and the Blueprint compiled again, and only an edit that has no Revert stays, which the reply says.
    const auto PutBack = [&Context, Blueprint, &Revert]() -> FString
    {
        UPackage* Package = Blueprint->GetPackage();
        FText ReloadError;
        TArray<UPackage*> Reload{Package};
        if (Context.BlueprintCleanBefore == 1 && FPackageName::DoesPackageExist(Package->GetName()) &&
            UPackageTools::ReloadPackages(Reload, ReloadError, EReloadPackagesInteractionMode::AssumePositive))
        {
            return TEXT(" The Blueprint was read back from disk: nothing was changed.");
        }
        if (Revert())
        {
            // Compiled again so the class matches its Blueprint; a Blueprint that failed for another reason still does.
            // Never saved: the reply says the asset was not saved, and the Blueprint may hold other unsaved edits.
            McpCompileBlueprint(Blueprint, nullptr, EBlueprintCompileOptions::SkipSave | EBlueprintCompileOptions::SkipGarbageCollection);
            return TEXT(" The edit was taken back out of the open Blueprint: it holds what it held before.");
        }
        return TEXT(" The edit is still in the open Blueprint, unsaved.");
    };
    // The compiler's reason, not a guess: a cooldown effect that grants no tags failed here as "unrelated graph errors".
    FString CompileError;
    if (!McpCompileBlueprintWithError(Blueprint, CompileError))
    {
        const FString Note = PutBack();
        Context.Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId,
            FString::Printf(TEXT("%s applied, but the Blueprint failed to compile, so the asset was NOT saved: %s.%s"), What,
                CompileError.IsEmpty() ? TEXT("the compiler gave no reason") : *CompileError, *Note),
            TEXT("COMPILE_FAILED"));
        return false;
    }
    if (!IsPersisted())
    {
        const FString Note = PutBack();
        Context.Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId,
            FString::Printf(TEXT("%s did not persist onto the compiled class, so the asset was NOT saved.%s"), What, *Note),
            TEXT("EDIT_NOT_APPLIED"));
        return false;
    }
    if (McpSafeOperations::McpSafeAssetSave(Blueprint))
    {
        return true;
    }
    Context.Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId,
        FString::Printf(TEXT("%s applied, but the asset could NOT be written to disk (file may be read-only or held by source control). The change exists only in this editor session."), What),
        TEXT("SAVE_FAILED"));
    return false;
}

}
