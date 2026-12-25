#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraphNode.h"
#include "Engine/Blueprint.h"
#include "Engine/MemberReference.h"
#include "UObject/StrongObjectPtr.h"

#include <initializer_list>

class FMcpBridgeWebSocket;
class FMulticastDelegateProperty;
class FObjectProperty;
class UEdGraph;
class UFunction;
class UEngineWireSubsystem;
class USCS_Node;

// Writes gameplay logic INTO a Blueprint asset from a recipe: variables, event
// dispatchers, custom events, functions, hooks on shared events, an Enhanced
// Input binding and event-graph steps. Every edit is an ordinary
// blueprint.build_graph step run in process, so the result is plain engine
// nodes that run in a packaged game without this plugin. All or nothing: a
// failed step, a Blueprint that stops compiling or a failed key mapping puts
// the Blueprint back as it was. The domain-facing guide is AGENTS.md in this
// folder; read it before writing a recipe.
namespace McpBlueprintBehaviour
{
/** Steps one Author call may run: room for the largest compiled models (the stealth guard with its senses, about
 *  1,500; the fire director, about 1,100 whatever its fuels), so a model's size is set by its design. The public
 *  build_graph keeps its own 200. */
constexpr int32 MaxAuthorSteps = 4000;
/** Comment on shared nodes no behaviour owns: event hubs, events a hook created,
 *  shared custom events. A replace never removes them. */
constexpr const TCHAR* HubTag = TEXT("MCP event hub");
/** Comment on the AddMappingContext registration nodes; never removed either. */
constexpr const TCHAR* InputContextTag = TEXT("MCP input context");

struct FPinState
{
    FGuid NodeGuid;
    FGuid PinId;
    TArray<TPair<FGuid, FGuid>> Links; // (node guid, pin id) of every LinkedTo entry
    FString DefaultValue;
    TWeakObjectPtr<UObject> DefaultObject;
    FText DefaultTextValue;
};

struct FNodeState
{
    FGuid NodeGuid;
    FString Comment;
    ENodeEnabledState EnabledState = ENodeEnabledState::Enabled;
    bool bUserSetEnabledState = false;
    bool bCommentBubbleVisible = false;
    TOptional<FMemberReference> Variable; // a variable node's reference: its own Blueprint's member or another object's
};

/** What Restore puts back. Pointers are only compared, never kept past the request. */
struct FSnapshot
{
    struct FGraphCopy { TWeakObjectPtr<UEdGraph> Original; FName Name; TSharedPtr<TStrongObjectPtr<UEdGraph>> Copy; bool bFunction; };
    struct FDefault { FString Path; FName Name; FString Text; };
    TArray<FGraphCopy> Copies;
    mutable TArray<FDefault> Defaults;
    bool bRecoveryReady = true;
    TSet<FGuid> NodeGuids;
    TArray<FNodeState> Nodes;
    TArray<FPinState> Pins;
    TSet<UEdGraph*> Graphs;                  // function, dispatcher and event graphs
    TArray<FBPVariableDescription> Variables; // NewVariables, defaults and flags included
    TSet<USCS_Node*> ScsNodes;
    TSet<UObject*> Timelines;                 // timeline templates, which a removed Timeline node would take along
    bool bCompiled = false;                   // compile status before the call
    bool bPackageDirty = false;
};

/** Records the Blueprint for Restore. Compiles it first when its status is Dirty or
 *  Unknown, to learn whether it compiled before the call. A domain that adds SCS
 *  components takes this BEFORE its edits and passes it to Author, so one rollback
 *  also removes those components. */
ENGINEWIRE_API FSnapshot TakeSnapshot(UBlueprint* Blueprint);

/** Puts the Blueprint back to Before (a TakeSnapshot taken before a caller's edits and Author calls, which a later
 *  step of the caller's own then failed) and, with bSave, saves it, unless its package was already dirty at Before.
 *  Restores removed graph nodes and recorded defaults. False means recovery or the requested save was incomplete. */
ENGINEWIRE_API bool RestoreSnapshot(UBlueprint* Blueprint, const FSnapshot& Before, bool bSave = true);

/** Puts a Blueprint back after a build_graph batch failed (Before taken before step 0), without writing a partial rollback. Results holds a row per step that ran, the failed one last (each row's
 *  index names its step), which it cuts to that row (the others name undone nodes). Report, when given, gets what Restore reports. Returns the reply's sentence on
 *  what remains. */
FString UndoBatch(UBlueprint* Blueprint, const FSnapshot& Before, const TArray<TSharedPtr<FJsonValue>>& Steps,
                  TArray<TSharedPtr<FJsonValue>>& Results, const TSharedPtr<FJsonObject>& Report = nullptr);

struct FAuthorResult
{
    /** The behaviour is in the Blueprint and the Blueprint was saved. */
    bool bApplied = false;
    /** One sentence for the reply; on failure it names the recipe step that failed. */
    FString Message;
    /** Set when !bApplied: the failing step's own code or one of the Author codes (AGENTS.md). */
    FString ErrorCode;
    /** Always set; send it as the reply's result. */
    TSharedPtr<FJsonObject> Report;
};

/** Parses recipe JSON text. Every string VALUE that is exactly "{{Name}}" becomes
 *  Values[Name] with its own JSON type (a number stays a number); nothing is spliced
 *  into text. Null with OutError on bad JSON, a placeholder with no value, or a
 *  string that holds "{{" without being exactly one placeholder. */
TSharedPtr<FJsonObject> ParseRecipe(const FString& RecipeJson, const TMap<FString, TSharedPtr<FJsonValue>>& Values,
                                    FString& OutError);

/** ParseRecipe on this plugin's Resources/Recipes/<Domain>/<Name>.json (file text cached
 *  for the editor session). Domain and Name are letters, digits and underscores. */
ENGINEWIRE_API TSharedPtr<FJsonObject> LoadRecipe(const FString& Domain, const FString& Name,
                                   const TMap<FString, TSharedPtr<FJsonValue>>& Values, FString& OutError);

/** Builds Recipe into the Blueprint at BlueprintPath, all or nothing. Refused during PIE.
 *  Game thread only; the caller sends the reply:
 *  SendAutomationResponse(Socket, RequestId, R.bApplied, R.Message, R.Report, R.ErrorCode).
 *  Before: a TakeSnapshot the caller made before its own edits; any failure undoes them too. */
ENGINEWIRE_API FAuthorResult Author(UEngineWireSubsystem& Bridge, const FString& RequestId,
                     const TSharedPtr<FMcpBridgeWebSocket>& Socket, const FString& BlueprintPath,
                     const TSharedPtr<FJsonObject>& Recipe, const FSnapshot* Before = nullptr, bool bSave = true);

/** LoadRecipe + Author for a handler whose own reply carries the behaviour as one part (a created door that also
 *  opens): on failure it sends the refusal (INVALID_RECIPE, or Author's reply) and returns false; on success it sets
 *  compiled on Result and returns true, and the caller sends its reply. */
ENGINEWIRE_API bool AuthorRecipeFile(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket,
                      UBlueprint* Blueprint, const FString& Domain, const FString& Name,
                      const TMap<FString, TSharedPtr<FJsonValue>>& Values, const TSharedPtr<FJsonObject>& Result);

/** The variableType ("Class:<path>") for a recipe's class variable Name that will hold Value: the class the Blueprint's
 *  Name already holds when Value derives from it, else Base. A recipe never retypes a variable, so a variable typed to
 *  the first value's own class refused a later run with an unrelated one (VARIABLE_TYPE_CONFLICT). */
FString ClassVariableType(const UBlueprint* Blueprint, const TCHAR* Name, const UClass* Value, const UClass* Base);

/** "MCP behaviour: <Tag> #<NodeGuid>": the NodeComment that marks Node as owned by Tag.
 *  A pasted copy gets a new guid, so it no longer matches and is never removed. */
FString OwnerTag(const FString& Tag, const UEdGraphNode& Node);

/** Every node the behaviour Tag owns; FindOwned(BP, Tag).Num() > 0 means it is installed. */
ENGINEWIRE_API TArray<UEdGraphNode*> FindOwned(const UBlueprint* Blueprint, const FString& Tag);

// ---- Internal: shared by the .cpp files of this folder, not for domain handlers. ----
namespace Detail
{
/** A recipe checked against the Blueprint and flattened to build_graph steps. Nothing
 *  in the Blueprint changes while a plan is built (input assets are created last). */
struct FPlan
{
    FString Tag;
    bool bReplace = true;
    UEdGraph* Page = nullptr;                      // event graph page of hooks and event-graph steps
    TArray<TSharedPtr<FJsonValue>> Ops;            // the build_graph steps, in order
    TArray<FString> Labels;                        // where each step came from in the recipe
    TArray<TSharedPtr<FJsonObject>> Hooks;         // recipe hooks plus the input registration hook
    TArray<TSharedPtr<FJsonObject>> CustomEvents;
    TArray<TSharedPtr<FJsonObject>> Variables;
    TSet<FName> Rebuilt;                           // functions and custom events the recipe declares
    TMap<FString, FString> SharedStepTags;         // step id -> tag of a node no behaviour owns
    TSharedPtr<FJsonObject> Input;                 // the input report; null without an input section
    FString InputId, ActionPath, ContextPath, Key; // resolved input assets (object paths) and key
    bool bCreateAction = false;
    bool bCreateContext = false;
};

/** Nodes made before the batch and what their "$id" references mean. */
struct FWiring
{
    TMap<FString, FString> NodeRefs;               // id -> node guid
    TMap<FString, FString> ThenPins;               // id -> the pin "$id.then" names
    TMap<FGuid, FString> SharedTags;               // node guid -> tag, for nodes no behaviour owns
    TArray<TSharedPtr<FJsonValue>> Report;         // one entry per hook
};

/** What a hook names, resolved; Existing is null when the event must be created. */
struct FHookTarget
{
    FString Label;
    UEdGraphNode* Existing = nullptr;
    UFunction* Function = nullptr;                 // an overridable event
    UFunction* ParentCall = nullptr;               // what a new override of it must call first
    FObjectProperty* Component = nullptr;          // or a component-bound event
    FMulticastDelegateProperty* Delegate = nullptr;
};

// Recipe.cpp
bool CheckKeys(const TSharedPtr<FJsonObject>& Object, std::initializer_list<const TCHAR*> Allowed, const FString& Where,
               FString& OutError);
bool ObjectsIn(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, TArray<TSharedPtr<FJsonObject>>& Out,
               FString& OutError);
void AddOp(FPlan& Plan, const TSharedPtr<FJsonObject>& Step, const FString& Label);
bool BuildPlan(UEngineWireSubsystem& Bridge, const FString& RequestId, UBlueprint* Blueprint,
               const TSharedPtr<FJsonObject>& Recipe, FPlan& Plan, const TSharedPtr<FJsonObject>& Report,
               FString& OutError, FString& OutCode);
// Dispatchers.cpp
// Empty when the Blueprint's existing dispatcher Name has the recipe's parameters, else what differs.
FString DispatcherSignatureMismatch(UBlueprint* Blueprint, const FString& Name, const TSharedPtr<FJsonObject>& Declared);
// Members.cpp: variables, dispatchers, custom events and functions (checked, then flattened).
bool PlanMembers(UBlueprint* Blueprint, const TSharedPtr<FJsonObject>& Recipe, FPlan& Plan, FString& OutError,
                 FString& OutCode);
// False with OutCode DEFAULT_NOT_APPLIED, or PATH_NOT_PERMITTED when a new default would change a copy outside a held
// caller's paths.
bool CommitVariables(UBlueprint* Blueprint, const FPlan& Plan, const FSnapshot& Before,
                     const TSharedPtr<FJsonObject>& Report, FString& OutError, FString& OutCode);
// HookEvents.cpp
bool CheckRecipeIds(const FPlan& Plan, FString& OutError);
bool ResolveHookTarget(UBlueprint* Blueprint, const TSharedPtr<FJsonObject>& Hook, FHookTarget& Out, FString& OutError,
                       FString& OutCode);
void PlaceBelow(const UEdGraph& Page, UEdGraphNode& Node);
/** The event (and the call to its parent implementation), tagged shared in SharedTags. */
UEdGraphNode* CreateHookEvent(UEdGraph& Page, const FHookTarget& Target, TMap<FGuid, FString>& SharedTags);
// Hooks.cpp
bool CheckHooks(UBlueprint* Blueprint, FPlan& Plan, FString& OutError, FString& OutCode);
bool WireHooks(UBlueprint* Blueprint, const FPlan& Plan, FWiring& Out, FString& OutError, FString& OutCode);
void RewriteRefs(const FPlan& Plan, const FWiring& Wiring);
// Input.cpp and InputAssets.cpp
/** The one project-wide mapping context used when neither the caller nor the Blueprint names one. */
constexpr const TCHAR* DefaultInputContext = TEXT("/Game/Input/IMC_MCP");
bool PlanInput(UBlueprint* Blueprint, const TSharedPtr<FJsonObject>& Recipe, FPlan& Plan,
               const TSharedPtr<FJsonObject>& Report, FString& OutError, FString& OutCode);
bool CreateInputAssets(UEngineWireSubsystem& Bridge, const FString& RequestId, const FPlan& Plan,
                       FString& OutError, FString& OutCode);
bool EnsureKeyMapping(UEngineWireSubsystem& Bridge, const FString& RequestId, const FPlan& Plan,
                      FString& OutError);
bool EnhancedInputLoaded();
bool CheckDefaultInputClasses(const TSharedPtr<FJsonObject>& Input, const TSharedPtr<FJsonObject>& Report,
                              FString& OutError, FString& OutCode);
FString DefaultActionPath(UBlueprint* Blueprint, const FString& Tag);
/** The first mapping context an AddMappingContext node of the Blueprint registers; bOutWanted when Wanted is one. */
UObject* RegisteredContext(UBlueprint* Blueprint, const UObject* Wanted, bool& bOutWanted);
bool AppendRegistration(FPlan& Plan, bool bPawn, FString& OutError);
bool CreateInputAsset(UEngineWireSubsystem& Bridge, const FString& RequestId, bool bContext, const FString& Path,
                      TArray<FString>& OutCreated, FString& OutError, FString& OutCode);
// Snapshot.cpp and Ownership.cpp
bool IsOwnedBy(const UEdGraphNode& Node, const FString& Tag);
/** True for a node any behaviour owns (whatever its tag). */
bool IsBehaviourOwned(const UEdGraphNode& Node);
bool IsFunctionOwnedBy(const UEdGraph* Graph, const FString& Tag);
FString CheckRemovable(UBlueprint* Blueprint, const FString& Tag, const TSet<FName>& Rebuilt);
int32 RemoveOwned(UBlueprint* Blueprint, const FString& Tag);
/** Puts the Blueprint back as Before and compiles it: the undo step handed over for the call first, then what is left from
 *  the snapshot. Report gets afterRollback and rolledBack, and undoBufferReset with an undo block when that compile
 *  cleared the editor's undo history. Returns how many nodes of Before are gone for good (a snapshot rebuilds none). */
void KeepGraphs(UBlueprint* Blueprint, FSnapshot& Before);
void ReinstateGraphs(UBlueprint* Blueprint, const FSnapshot& Before);
void KeepDefaults(UBlueprint* Blueprint, FName Name, const FSnapshot& Before);
bool RestoreDefaults(const FSnapshot& Before);
int32 Restore(UBlueprint* Blueprint, const FSnapshot& Before, const TSharedPtr<FJsonObject>& Report);
// NodeShape.cpp: a node's pins whose ids Known lacks (a write grew them) taken off by the node's own remover, and a
// variable node's reference as State had it.
void RemoveGrownPins(UEdGraphNode& Node, const TSet<FGuid>& Known);
TOptional<FMemberReference> VariableOf(const UEdGraphNode& Node);
void RestoreVariable(UEdGraphNode& Node, const FNodeState& State);
void TagNew(UBlueprint* Blueprint, const FSnapshot& Before, const FString& Tag, const TMap<FGuid, FString>& SharedTags);
/** The first node added since Before with an exec input nothing is wired to (one the compiler prunes), or empty. */
FString NeverRuns(UBlueprint* Blueprint, const FSnapshot& Before);
} // namespace Detail
} // namespace McpBlueprintBehaviour
