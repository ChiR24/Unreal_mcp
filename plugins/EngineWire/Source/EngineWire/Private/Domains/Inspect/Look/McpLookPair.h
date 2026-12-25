#pragma once
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"

namespace McpLook
{
inline bool PublishPair(const FString& Base, TArrayView<const uint8> Pixels, const FString& Metadata, bool bReplace, FString& Why)
{
    const FString Image = Base + TEXT(".exr"), Meta = Base + TEXT(".json");
    TArray<uint8> Previous, OldJson;
    FMcpProjectFileStamp Prior, PriorMeta, Written, WrittenMeta;
    if (!McpReadProjectFile(Image, Previous, Prior, Why) || !McpReadProjectFile(Meta, OldJson, PriorMeta, Why)) return false;
    if (!bReplace && (Prior.bValid || PriorMeta.bValid)) { Why = TEXT("Baseline already exists."); return false; }
    if ((Prior.bValid && !McpMayChangeProjectFile(Image, Prior, Why)) ||
        (PriorMeta.bValid && !McpMayChangeProjectFile(Meta, PriorMeta, Why))) return false;
    bool bChanged = false;
    if (!McpReplaceProjectFile(Image, Pixels, Prior, Written, Why, &bChanged)) {
        if (bChanged) Why += TEXT(" Image rollback incomplete; check the prior image before retrying.");
        return false;
    }
    const FTCHARToUTF8 Utf8(*Metadata);
    if (McpReplaceProjectFile(Meta, MakeArrayView(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()), PriorMeta, WrittenMeta, Why, &bChanged)) return true;
    if (bChanged) Why += TEXT(" Metadata rollback incomplete; inspect both baseline files.");
    FString Error;
    const bool bRestored = Prior.bValid ? McpReplaceProjectFile(Image, Previous, Written, WrittenMeta, Error) : McpRemoveProjectFile(Image, Written, Error);
    if (!bRestored) Why += TEXT(" Image rollback failed: ") + Error;
    return false;
}
}
