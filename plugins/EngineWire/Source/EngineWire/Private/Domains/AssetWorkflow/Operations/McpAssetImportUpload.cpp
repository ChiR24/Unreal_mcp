// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Operations/McpAssetImportUpload.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

namespace McpImportUpload
{
namespace
{
// A file name alone (no folder, no "..") of letters, digits, spaces, '_', '-' and '.', with an extension.
bool PlainName(const FString& Name)
{
    if (Name.IsEmpty() || Name.Len() > 128 || Name.StartsWith(TEXT(".")) || Name.Contains(TEXT("..")) || FPaths::GetExtension(Name).IsEmpty())
    {
        return false;
    }
    for (const TCHAR Char : Name)
    {
        if (!FChar::IsAlnum(Char) && Char != TEXT('_') && Char != TEXT('-') && Char != TEXT('.') && Char != TEXT(' '))
        {
            return false;
        }
    }
    return true;
}
} // namespace

FStaged::~FStaged()
{
    if (!bKeep)
    {
        IFileManager::Get().DeleteDirectory(*Folder, false, true);
    }
}

TSharedPtr<FStaged> Write(const TSharedPtr<FJsonObject>& Payload, FString& OutSourcePath, FString& OutWhy, FString& OutCode)
{
    const auto Refuse = [&](const FString& Why, const TCHAR* Code) -> TSharedPtr<FStaged>
    {
        OutWhy = Why;
        OutCode = Code;
        return nullptr;
    };
    FString Data, Name;
    Payload->TryGetStringField(TEXT("sourceData"), Data);
    Payload->TryGetStringField(TEXT("fileName"), Name);
    if (!PlainName(Name))
    {
        return Refuse(FString::Printf(TEXT("fileName '%s' must be a file name alone with its extension (NN_Tiny.onnx, Crate.fbx): letters, digits, spaces, '_', '-' and '.'."), *Name),
                      TEXT("INVALID_ARGUMENT"));
    }
    Data.TrimStartAndEndInline();
    if (Data.IsEmpty())
    {
        return Refuse(TEXT("sourceData is empty: send the file's bytes as base64."), TEXT("INVALID_ARGUMENT"));
    }
    // The code the schema's maxLength refuses it with through /mcp, so every door answers it alike.
    if (static_cast<int64>(Data.Len()) / 4 * 3 > MaxBytes)
    {
        return Refuse(FString::Printf(TEXT("sourceData holds over %lld MB; put a file this large inside the project folder and pass sourcePath."), MaxBytes / (1024 * 1024)),
                      TEXT("OUT_OF_RANGE"));
    }
    TArray<uint8> Bytes;
    if (!FBase64::Decode(Data, Bytes) || Bytes.Num() == 0)
    {
        return Refuse(TEXT("sourceData is not base64."), TEXT("INVALID_ARGUMENT"));
    }
    const FString Folder = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("Imports"), FGuid::NewGuid().ToString(EGuidFormats::Digits));
    OutSourcePath = FPaths::ConvertRelativePathToFull(FPaths::Combine(Folder, Name));
    TSharedPtr<FStaged> Staged = MakeShared<FStaged>(FPaths::ConvertRelativePathToFull(Folder));
    if (!IFileManager::Get().MakeDirectory(*Folder, true) || !FFileHelper::SaveArrayToFile(Bytes, *OutSourcePath))
    {
        return Refuse(FString::Printf(TEXT("Could not write the file sent to %s."), *OutSourcePath), TEXT("WRITE_FAILED"));
    }
    return Staged;
}
} // namespace McpImportUpload
