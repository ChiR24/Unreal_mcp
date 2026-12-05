#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// system_control save_recipe / run_recipe / list_recipes: an agent's working multi-call script kept in the project as
// a named recipe with parameters, so a later agent runs it as one checked call. A recipe is a run_script script
// (Domains/Scripts) plus parameter names, stored under Saved/EngineWire/Recipes/<name>.json. save checks it statically
// (the same check run_script makes, its parameters bound), then keeps it only once it passed its tests: each test
// runs the script with its args as run_recipe would, judges its expect (execute's expect language) on the editor the run
// left, and is taken back whatever the outcome (the restore point rolled back, the assets its own steps created
// deleted). A failed test saves nothing and says what failed: the step or expectation that stopped the run, or each
// assertion with what was found and the call that fixes it when the verdict knows one. A kept recipe holds its tests and
// is verified with the engine version. run binds the arguments as (let name value) forms on the script's first line and
// runs it exactly as run_script runs a script (the per-step gate, the consent list, the rollback); a run that succeeds
// marks the recipe verified again. A step that deletes what existed before a test is not undone by the rollback: such a
// recipe lists it under destructive, which raises save_recipe's consent to run_recipe's.
namespace McpRecipes
{
bool HandleSave(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                const TSharedPtr<FMcpBridgeWebSocket>& Socket);
bool HandleRun(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
               const TSharedPtr<FMcpBridgeWebSocket>& Socket);
bool HandleList(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                const TSharedPtr<FMcpBridgeWebSocket>& Socket);

/** Saved/EngineWire/Recipes, where every recipe is a <name>.json file. */
FString Dir();
/** A saved recipe, or null: no such file, a name that is no file name, or a file that does not parse. */
TSharedPtr<FJsonObject> Load(const FString& Name);
/**
 * The recipes the gateway's search lists beside its capabilities (McpRecipesSearch.cpp): those whose name and summary
 * name every content word of the request, or at least two of them, most words first, at most Max. Each row is
 * {name, summary, paramNames, verified?, nextCall} with nextCall the describe of system_control.run_recipe. Runs on
 * the socket thread that answers search: files and JSON only, no editor API.
 */
TArray<TSharedPtr<FJsonValue>> SearchRows(const TArray<FString>& ContentWords, int32 Max);

namespace RecipeParts
{
/** A JSON value as the script language writes it: numbers and true/false bare, text quoted, (list ...), (obj :"key" ...). */
FString ToScript(const TSharedPtr<FJsonValue>& Value);
} // namespace RecipeParts
} // namespace McpRecipes
