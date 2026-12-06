#pragma once

// IAssetTools::CreateAsset and DuplicateAsset held to McpCheckNewAssetPath first: a handler that makes an asset through a
// factory, or copies one, never makes it in engine content, outside a restricted caller's prefixes, over an existing
// asset, or under a name on which AssetTools opens a modal dialog at the user. Handlers call these, never the engine calls.

#include "AssetToolsModule.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "IAssetTools.h"
#include "Modules/ModuleManager.h"

class UFactory;

namespace McpAssetToolsCreateDetail
{
inline bool Check(const FString &Name, const FString &Folder, FString &OutError, FString &OutCode)
{
  FString Reason;
  if (!McpAssetToolsCanCreate(Folder, Name, Reason))
  {
    OutError = FString::Printf(TEXT("%s/%s cannot be created: %s Nothing was created."), *Folder, *Name, *Reason);
    OutCode = TEXT("INVALID_PATH");
    return false;
  }
  return McpCheckNewAssetPath(Folder / Name, OutError, OutCode);
}
} // namespace McpAssetToolsCreateDetail

// A new asset Folder/Name of Class made by Factory (or AssetTools' own factory for the class when null), or null with
// OutError and OutCode.
inline UObject *McpCreateAssetChecked(const FString &Name, const FString &Folder, UClass *Class, UFactory *Factory, FString &OutError, FString &OutCode)
{
  if (!McpAssetToolsCreateDetail::Check(Name, Folder, OutError, OutCode))
  {
    return nullptr;
  }
  UObject *Made = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get().CreateAsset(Name, Folder, Class, Factory);
  if (!Made)
  {
    OutError = FString::Printf(TEXT("%s/%s could not be created."), *Folder, *Name);
    OutCode = TEXT("CREATE_FAILED");
  }
  return Made;
}

// A copy of Source at Folder/Name, or null with OutError and OutCode.
inline UObject *McpDuplicateAssetChecked(const FString &Name, const FString &Folder, UObject *Source, FString &OutError, FString &OutCode)
{
  if (!Source)
  {
    OutError = TEXT("There is no asset to copy.");
    OutCode = TEXT("ASSET_NOT_FOUND");
    return nullptr;
  }
  if (!McpAssetToolsCreateDetail::Check(Name, Folder, OutError, OutCode))
  {
    return nullptr;
  }
  UObject *Made = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get().DuplicateAsset(Name, Folder, Source);
  if (!Made)
  {
    OutError = FString::Printf(TEXT("%s could not be copied to %s/%s."), *Source->GetPathName(), *Folder, *Name);
    OutCode = TEXT("DUPLICATE_FAILED");
  }
  return Made;
}

// The same, for an object path or package path (/Game/A/Thing) copied to another (/Game/B/Thing).
inline UObject *McpDuplicateAssetChecked(const FString &SourcePath, const FString &DestinationPath, FString &OutError, FString &OutCode)
{
  const FString Package = FPackageName::ObjectPathToPackageName(DestinationPath);
  UObject *Source = LoadObject<UObject>(nullptr, *SourcePath, nullptr, LOAD_NoWarn);
  if (!Source && !SourcePath.Contains(TEXT(".")))
  {
    Source = LoadObject<UObject>(nullptr, *(SourcePath + TEXT(".") + FPackageName::GetShortName(SourcePath)), nullptr, LOAD_NoWarn);
  }
  return McpDuplicateAssetChecked(FPackageName::GetShortName(Package), FPackageName::GetLongPackagePath(Package), Source, OutError, OutCode);
}
