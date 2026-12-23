#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/BlueprintGraph/Code/McpGraphCodeParse.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// save_recipe's parts shared by McpRecipes.cpp (the store and the handlers) and McpRecipeTrials.cpp (the tests a recipe
// passes before it is kept).
namespace McpRecipes
{
namespace RecipeParts
{
/** A recipe's name is its file name: letters, digits and underscores only. */
bool ValidName(const FString& Name);
FString PathOf(const FString& Name);
bool Store(const FString& Name, const TSharedPtr<FJsonObject>& Recipe);
/** (let name value) for each parameter, on one line placed before the script's first line. */
FString Bound(const TArray<FString>& Params, const TSharedPtr<FJsonObject>& Args);

// One test of save_recipe: the arguments it runs the script with and what must hold after.
struct FTest
{
    TSharedPtr<FJsonObject> Args;
    TArray<FString> Expect;
};

/** The (expect ...) forms in a script, at any depth. */
int32 CountExpects(const TArray<McpGraphCode::FSExpr>& Forms);
/** tests: 1-8 of {args, expect}; false with OutError and OutCode (RECIPE_UNTESTED, RECIPE_ARGS, RECIPE_TEST_INVALID). */
bool ReadTests(const TSharedPtr<FJsonObject>& Payload, const TArray<FString>& Params, int32 ScriptExpects, TArray<FTest>& Out,
               FString& OutError, FString& OutCode);

// save_recipe's trial runs, one after another (a run may wait on a step across ticks), then the one reply.
struct FSaveTrials
{
    explicit FSaveTrials(UEngineWireSubsystem& InBridge) : Bridge(InBridge) {}
    UEngineWireSubsystem& Bridge;
    FString RequestId;
    TSharedPtr<FMcpBridgeWebSocket> Socket;
    FString Name;
    TSharedPtr<FJsonObject> Recipe;
    TArray<FTest> Tests;
    TArray<FString> Destructive;
    bool bOverwrite = false;
    int32 At = 0;
    TArray<TSharedPtr<FJsonValue>> Rows; // one per test run: {test, passed, steps, verdicts, error?, restored}
    bool bAllRestored = true;
};

/** Runs the next trial, or ends with the one reply: the recipe stored and verified, or RECIPE_TEST_FAILED. */
void NextTrial(const TSharedRef<FSaveTrials>& Trials);

/** What run_recipe does once Name's script RanScript ran: when every step held, the recipe as it is then is stamped
 *  verified, if it still holds that script. Read when the run starts: for a caller held to paths it does nothing, as
 *  the recipe file is every caller's (save_recipe is refused it) and its run reached only its own paths. */
TFunction<void(bool)> StampWhenRun(const FString& Name, const FString& RanScript);
} // namespace RecipeParts
} // namespace McpRecipes
