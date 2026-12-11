// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;

// manage_asset import of a file the caller sends with the call (sourceData, base64, named fileName) instead of naming
// one on the editor's machine: an MCP client on another machine, or one that only holds the bytes, can import too. The
// file is written under the project's Saved/MCP/Imports/<guid>/ and imported from there. An import that makes an asset
// keeps it there as that asset's source for reimport; a refused import, or one that makes nothing, removes its folder.
namespace McpImportUpload
{
/** The most bytes one call may send: their base64 (4 MiB, the schema's maxLength for sourceData) and the rest of the call
    fit the 5 MiB body the native transport reads (McpHttpBody::MaxBodySize). */
constexpr int64 MaxBytes = 3ll * 1024 * 1024;

/** The folder one sent file was written to: deleted with everything in it when the last reference goes, unless Keep()
    was called first. */
class FStaged
{
public:
    explicit FStaged(FString InFolder) : Folder(MoveTemp(InFolder)) {}
    ~FStaged();
    FStaged(const FStaged&) = delete;
    FStaged& operator=(const FStaged&) = delete;

    /** The import made an asset: the file stays as its source for reimport. */
    void Keep() { bKeep = true; }
    const FString& GetFolder() const { return Folder; }

private:
    FString Folder;
    bool bKeep = false;
};

/** Payload's sourceData written as fileName: OutSourcePath is the file, absolute under the project, and the result holds
    its folder. Null with why and code (INVALID_ARGUMENT: no fileName, a name with a folder or no extension, data that is
    not base64, or none; OUT_OF_RANGE: over MaxBytes; WRITE_FAILED), and then no folder is left. */
TSharedPtr<FStaged> Write(const TSharedPtr<FJsonObject>& Payload, FString& OutSourcePath, FString& OutWhy, FString& OutCode);
} // namespace McpImportUpload
