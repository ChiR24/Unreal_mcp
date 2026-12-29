// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

/** Writes Tags into Asset's metadata, in the undo step that is open, if one is. The caller records and marks the asset itself. */
ENGINEWIRE_API void McpSetAssetTags(UObject& Asset, const TArray<TPair<FString, FString>>& Tags);

/** Asset's metadata. UEditorAssetLibrary reads the same, but nothing while a game runs. */
TMap<FName, FString> McpReadAssetTags(UObject& Asset);
