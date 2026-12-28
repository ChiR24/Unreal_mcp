#pragma once

// What a level load would lose: the unsaved changes of the open levels, an untitled one's included, refused before
// any load replaces them (McpSafeOperationsMapLoad.h loads).

#include "Core/Journal/McpChangeJournal.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpChangeJournal { bool IsPristineTemplate(const UPackage* Package); }

namespace McpSafeOperations
{
inline bool ResolveExpectedMapPackageName(const FString& MapPath, FString& OutPackageName)
{
    OutPackageName = MapPath;
    if (OutPackageName.EndsWith(TEXT(".umap")))
    {
        OutPackageName.LeftChopInline(5);
    }

    if (FPackageName::IsValidLongPackageName(OutPackageName))
    {
        return true;
    }

    FString AbsoluteMapFilename = FPaths::ConvertRelativePathToFull(MapPath);
    FPaths::NormalizeFilename(AbsoluteMapFilename);
    return FPackageName::TryConvertFilenameToLongPackageName(
        AbsoluteMapFilename,
        OutPackageName);
}

// A dirty untitled world may have no undo entries (nontransactional edits, reset or pruning).
// A template observed at open stays pristine only until the next dirty mark or state change.
inline bool McpUntitledLevelHasEdits(const UPackage* Package)
{
    return Package && Package->IsDirty() && !McpChangeJournal::IsPristineTemplate(Package);
}

// Loading another map over levels with unsaved changes drops that work without a word: FEditorFileUtils::LoadMap never
// asks (only the editor's Open Level dialog does), so one session's load threw away another's edits. Empty when the
// load loses nothing; otherwise the refusal text ending in WayOut, with the packages in OutDetails. bDiscardUnsaved is the
// caller's word that its own may go (discardUnsaved): a caller held to paths still never drops another team's. Kept is a level
// whose changes are in the one loaded (save_as): it loses nothing.
inline FString McpRefuseLoadOverUnsavedLevels(const FString& MapPath, const TCHAR* WayOut, TSharedPtr<FJsonObject>& OutDetails,
                                              bool bDiscardUnsaved = false, const UPackage* Kept = nullptr)
{
    UWorld* OpenWorld = McpHandlerUtils::GetEditorWorldUnheld();
    FString Target;
    if (!OpenWorld || (ResolveExpectedMapPackageName(MapPath, Target)
                       && OpenWorld->GetOutermost()->GetName().Equals(Target, ESearchCase::IgnoreCase)))
    {
        return FString(); // the open map is not loaded again, so nothing is replaced
    }
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    TArray<TSharedPtr<FJsonValue>> Names;
    TArray<UPackage*> Lost;
    FString Untitled;
    bool bOthersLost = false;
    for (UPackage* Package : Dirty)
    {
        // An untitled level (/Temp) with edits is work too: LoadMap asks about none of them, so a level built in the
        // editor's startup map was dropped by the first load. Transient packages hold nothing anyone made.
        if (!Package || Package == Kept || Package->HasAnyFlags(RF_Transient) || Package->GetName().StartsWith(TEXT("/Transient/")) ||
            Package->GetName().StartsWith(TEXT("/Engine/Transient")) ||
            (Package->GetName().StartsWith(TEXT("/Temp/")) && !McpUntitledLevelHasEdits(Package)))
        {
            continue;
        }
        // Another team's unsaved level refuses the load too, but a caller held to paths is not told which or how many:
        // what the reply says is the same however many there are.
        if (!McpToldOfDirtyPackage(Package))
        {
            bOthersLost = true;
            continue;
        }
        if (bDiscardUnsaved)
        {
            continue;
        }
        Names.Add(MakeShared<FJsonValueString>(Package->GetName()));
        Lost.Add(Package);
        if (Untitled.IsEmpty() && Package->GetName().StartsWith(TEXT("/Temp/")))
        {
            Untitled = Package->GetName();
        }
    }
    if (Names.Num() == 0 && !bOthersLost)
    {
        return FString();
    }
    OutDetails = MakeShared<FJsonObject>();
    OutDetails->SetStringField(TEXT("levelPath"), MapPath);
    OutDetails->SetArrayField(TEXT("unsavedPackages"), Names);
    OutDetails->SetNumberField(TEXT("unsavedPackageCount"), Names.Num());
    // Whose change each one holds, as the headless refusal says: two apps sharing the editor could not tell their own
    // unsaved work from the other's.
    OutDetails->SetArrayField(TEXT("unsavedBy"), McpChangeJournal::UnsavedBy(Lost, 100));
    if (!Untitled.IsEmpty())
    {
        OutDetails->SetStringField(TEXT("untitledLevel"), Untitled);
    }
    // An untitled level has no file to save in place: only a save under a path of its own keeps it.
    const FString KeepUntitled = Untitled.IsEmpty()
        ? FString()
        : FString::Printf(TEXT(" %s is untitled: manage_level save_as with a savePath keeps it, and discardUnsaved true drops it."), *Untitled);
    if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
    {
        return FString::Printf(TEXT("Loading %s would discard the unsaved changes of %d level package(s), %s first.%s %s"),
                               *MapPath, Names.Num(), *Names[0]->AsString(), *KeepUntitled, WayOut);
    }
    const TCHAR* const Outside = TEXT("Level packages outside this caller's paths are neither named nor counted, and only their owners may save or drop them.");
    return Names.Num() == 0
        ? FString::Printf(TEXT("Loading %s would discard unsaved changes of level packages outside this caller's paths. %s"), *MapPath, Outside)
        : FString::Printf(TEXT("Loading %s would discard the unsaved changes of %d of this caller's level package(s), %s first.%s %s %s"),
                          *MapPath, Names.Num(), *Names[0]->AsString(), *KeepUntitled, WayOut, Outside);
}
}
