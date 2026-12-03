// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;

// manage_asset import of a file the caller sends with the call (sourceData, base64, named fileName) instead of naming
// one on the editor's machine: an MCP client on another machine, or one that only holds the bytes, can import too. The
// file is written under the project's Saved/MCP/Imports/<guid>/ and imported from there, so it stays the asset's source
// for reimport.
namespace McpImportUpload
{
/** The most bytes one call may send. */
constexpr int64 MaxBytes = 64ll * 1024 * 1024;

/** Payload's sourceData written as fileName: OutSourcePath is the file, absolute under the project. False with why and
    code (INVALID_ARGUMENT: no fileName, a name with a folder or no extension, data that is not base64, or none;
    PAYLOAD_TOO_LARGE; WRITE_FAILED). */
bool Write(const TSharedPtr<FJsonObject>& Payload, FString& OutSourcePath, FString& OutWhy, FString& OutCode);
} // namespace McpImportUpload
