// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

class UEngineWireSubsystem;

// The steps the Physics pack's looks are built from (the weather overlay, the fire's cells): material graph edits for
// build_material_graph, and one material action run in process through EngineWire's own manage_asset handler, its
// reply taken as data. Every look is authored by the material tools, never by hand-made expressions.
namespace McpPhysicsLook
{
/** {edit: Kind, id: Id, ...Fill}. */
TSharedPtr<FJsonObject> Edit(const TCHAR* Kind, const TCHAR* Id, TFunctionRef<void(FJsonObject&)> Fill);
/** connect_nodes From -> To ("$id.Pin" or "Main.Input"). */
TSharedPtr<FJsonValue> Link(const FString& From, const FString& To);
TSharedPtr<FJsonValue> Scalar(const TCHAR* Id, const TCHAR* Name, double Default);
TSharedPtr<FJsonValue> Colour(const TCHAR* Id, const TCHAR* Name, const FVector& Default);
/** add_math_node Operation; ConstB < 0 leaves B to be wired. */
TSharedPtr<FJsonValue> Math(const TCHAR* Id, const TCHAR* Operation, double ConstB = -1.0);

/** One material action (Payload's subAction under manage_asset) run in process. False with Why, Code (FailCode when the
 *  action named none). */
bool Run(UEngineWireSubsystem& Bridge, const FString& Id, const TSharedPtr<FJsonObject>& Payload, const TCHAR* FailCode, FString& Why, FString& Code);

/** The name a look's asset is made under and found again by: In as asset creation keeps it (SanitizeAssetName: a
 *  character that may not stand in a name made '_', runs of '_' made one, at most 64 characters). A name that would be
 *  cut at 64 ends in a hash of all of In, so two long names that share their first 64 characters stay two assets. */
FString AssetName(const FString& In);
} // namespace McpPhysicsLook
