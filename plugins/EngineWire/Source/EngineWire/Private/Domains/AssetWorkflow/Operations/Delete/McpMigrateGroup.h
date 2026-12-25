#pragma once
#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace McpMigrate
{
// Publish the package header last. Never combine new sidecars with a skipped or failed header.
inline bool CopyGroup(const FString& From, const FString& To, const TArray<FString>& Files, bool bOverwrite, bool bDryRun, bool& bSkipped, FString& Why)
{
    struct FMember { FString Path; TArray<uint8> Prior, Next; FMcpProjectFileStamp Was, Made; };
    TArray<FMember> Group;
    int64 RemainingBytes = 512LL * 1024 * 1024; // bound source plus prior bytes held across the group commit
    bSkipped = false;
    const FString* Header = Files.FindByPredicate([](const FString& Path) { return Path.EndsWith(TEXT(".uasset")) || Path.EndsWith(TEXT(".umap")); });
    if (!Header) { Why = TEXT("Sidecar without its package."); return false; }
    const FString Stem = FPaths::GetBaseFilename(*Header, false);
    TSet<FString> Extensions;
    for (const FString& File : Files) {
        const FString Ext = FPaths::GetExtension(File).ToLower();
        if (FPaths::GetBaseFilename(File, false) != Stem || Extensions.Contains(Ext)) { Why = TEXT("Ambiguous package members."); return false; }
        Extensions.Add(Ext);
    }
    if (Extensions.Contains(TEXT("uasset")) && Extensions.Contains(TEXT("umap"))) { Why = TEXT("Two package headers."); return false; }
    for (const TCHAR* Ext : {TEXT("uexp"), TEXT("ubulk"), TEXT("uasset"), TEXT("umap")}) {
        const FString Relative = FPaths::ChangeExtension(*Header, Ext);
        const FString Path = To / Relative;
        const bool bPresent = IFileManager::Get().FileExists(*Path);
        if (bPresent && !bOverwrite) { bSkipped = true; return true; }
        const FString* Source = Files.FindByPredicate([&](const FString& File) { return File.Equals(Relative, ESearchCase::IgnoreCase); });
        if (!Source) {
            if (bPresent) { Why = TEXT("Existing package has different sidecars; not overwritten."); return false; }
            continue;
        }
        FMember& Member = Group.AddDefaulted_GetRef();
        Member.Path = To / *Source;
        if (bDryRun) continue;
        const int64 Size = IFileManager::Get().FileSize(*(From / *Source));
        const int64 PreviousSize = IFileManager::Get().FileSize(*Member.Path);
        if (Size < 0 || Size > RemainingBytes || PreviousSize > RemainingBytes - Size) {
            Why = TEXT("Package is unavailable or exceeds the 512 MiB migration recovery limit."); return false;
        }
        RemainingBytes -= Size + FMath::Max<int64>(PreviousSize, 0);
        if (!FFileHelper::LoadFileToArray(Member.Next, *(From / *Source)) || Member.Next.Num() != Size) { Why = TEXT("Source unavailable."); return false; }
        if (!McpReadProjectFile(Member.Path, Member.Prior, Member.Was, Why) || (Member.Was.bValid && !McpMayChangeProjectFile(Member.Path, Member.Was, Why))) return false;
        if (Member.Was.bValid && Member.Prior.Num() != PreviousSize) { Why = TEXT("The destination changed while preparing the package."); return false; }
        if (!bOverwrite && Member.Was.bValid) { bSkipped = true; return true; }
    }
    if (bDryRun) return true;
    for (int32 I = 0; I < Group.Num(); ++I) {
        FMember& Part = Group[I];
        bool bChanged = false;
        if (McpReplaceProjectFile(Part.Path, Part.Next, Part.Was, Part.Made, Why, &bChanged)) continue;
        if (bChanged && !Part.Made.bValid) Why += TEXT("; could not verify the last write");
        for (int32 J = bChanged && Part.Made.bValid ? I : I - 1; J >= 0; --J) {
            FMember& Previous = Group[J];
            FMcpProjectFileStamp Restored;
            FString Error;
            const bool bRestored = Previous.Was.bValid ? McpReplaceProjectFile(Previous.Path, Previous.Prior, Previous.Made, Restored, Error)
                                                       : McpRemoveProjectFile(Previous.Path, Previous.Made, Error);
            if (!bRestored) Why += TEXT("; rollback failed: ") + Error;
        }
        return false;
    }
    return true;
}
}
