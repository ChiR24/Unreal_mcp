#pragma once

#include "Domains/Blueprint/McpBPActionContext.h"

// Declarations shared by the Blueprint domain's files; McpBPActionContext.h includes this header.
class UK2Node_EditablePinBase;
namespace McpScsPropagate { struct FDefaults; }

namespace McpBlueprintHandlers {
ENGINEWIRE_API FBlueprintActionContext BuildBlueprintActionContext(
    UEngineWireSubsystem &Bridge, const FString &RequestId,
    const FString &Action, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
ENGINEWIRE_API bool ActionMatchesPattern(const FBlueprintActionContext &Context,
                          const TCHAR *Pattern);
ENGINEWIRE_API FString ResolveBlueprintRequestedPath(
    const TSharedPtr<FJsonObject> &LocalPayload);
// The request's Blueprint path, or empty after refusing "<Action> requires a blueprint path." (INVALID_BLUEPRINT_PATH).
FString RequireBlueprintPath(const FBlueprintActionContext &Context, const TCHAR *Action);
// LoadBlueprintAsset, or null after refusing "Failed to load blueprint" (BLUEPRINT_NOT_FOUND, the loader's reason as error).
UBlueprint *LoadBlueprintOrReply(const FBlueprintActionContext &Context, const FString &Path, FString &OutNormalized);
UBlueprint *ResolveScsBlueprint(const TSharedPtr<FJsonObject> &Payload);
// variableNames then variableName, without repeats: set_variable_metadata and remove_variable read a list the same way.
TArray<FString> McpReadVariableNames(const TSharedPtr<FJsonObject> &Payload);
// Each name takes the Blueprint's own spelling (case-insensitive); OutMissing gets the names it lacks, OutKnown its variables.
void McpMatchVariableNames(const UBlueprint *Blueprint, TArray<FString> &InOutNames, TArray<FString> &OutMissing,
                           TArray<FString> &OutKnown);
void FEngineWire_AddUserDefinedPin(UK2Node *Node,
                                            const FString &PinName,
                                            const FString &PinType,
                                            EEdGraphPinDirection Direction);
// Each {name, type} object of Params as a user pin of Node in Direction (anything else in Params is skipped);
// bSkipExisting leaves a name the node already has alone.
void FEngineWire_AddUserPins(UK2Node_EditablePinBase *Node, const TArray<TSharedPtr<FJsonValue>> &Params,
                             EEdGraphPinDirection Direction, bool bSkipExisting = false);
// The user-defined function graph named Name, in any case; null when the Blueprint has none.
UEdGraph *FindFunctionGraph(UBlueprint *Blueprint, const FString &Name);
UFunction *FEngineWire_ResolveFunction(UBlueprint *Blueprint,
                                                const FString &FunctionName);
UEdGraphNode *MakeVariableNodeForMcp(UBlueprint *BP, UEdGraph *TargetGraph,
                                     const FString &NodeTypeLower,
                                     const FString &VariableName,
                                     const FString &MemberClass,
                                     FString &OutErrorMessage,
                                     FString &OutErrorCode,
                                     TSharedPtr<FJsonObject> &OutErrorResult);
FName FEngineWire_ResolveMetadataKey(const FString &RawKey);
// Writes each metadata pair on each variable (an empty value removes the key, category moves the variable) and answers
// the keys as the engine spells them. The caller compiles and saves.
TArray<FString> McpWriteVariableMetadata(UBlueprint *Blueprint, const TArray<FName> &Variables, const FJsonObject &Metadata);
TSharedPtr<FJsonObject> FEngineWire_BuildVariableJson(
    const UBlueprint *Blueprint, const FBPVariableDescription &VarDesc);
TSharedPtr<FJsonObject> FEngineWire_CollectBlueprintDefaults(
    UBlueprint *Blueprint, const TArray<TSharedPtr<FJsonValue>> &Variables);

struct FModifyScsState {
  FString BlueprintPath;
  const TArray<TSharedPtr<FJsonValue>> *OperationsArray = nullptr;
  bool bCompile = false;
  bool bSave = false;
  FString NormalizedBlueprintPath;
  TArray<TSharedPtr<FJsonValue>> DeferredOps;
  TArray<FString> LocalWarnings;
  TArray<TSharedPtr<FJsonValue>> FinalSummaries;
  bool bOk = false;
  bool bSaveResult = false;
};

bool PrepareModifyScsPayload(const FBlueprintActionContext &Context,
                             FModifyScsState &State);
bool ResolveModifyScsTarget(const FBlueprintActionContext &Context,
                            FModifyScsState &State);
// Answers an empty operations list itself (success, nothing to do); false then.
bool RequireModifyScsOperations(const FBlueprintActionContext &Context,
                                FModifyScsState &State);
bool ValidateModifyScsOperations(const FBlueprintActionContext &Context,
                                 FModifyScsState &State);
bool LoadModifyScsBlueprint(const FBlueprintActionContext &Context,
                            FModifyScsState &State, UBlueprint *&LocalBP,
                            USimpleConstructionScript *&LocalSCS);
// Reads into Defaults, before the edit Op writes Template, the value of each path it writes: each part of its transform
// that moves, each property its bag names (a collision key with all its setter writes), the mesh and the material when it
// gives them. A placed copy is written only where the template's value changes and the copy still holds the old one
// (McpScsPropagate::FDefaults::Propagate).
void CaptureScsOpEdits(McpScsPropagate::FDefaults &Defaults, UActorComponent *Template, const TSharedPtr<FJsonObject> &Op);
// True when the batch Ops would write a value to a component of a copy of LocalBP placed in a level outside the active
// caller's paths (a copy that follows a value an edit changes, or any copy for a value set on a component the batch
// adds), read before any operation runs (McpBPModifyScsReach.cpp).
bool ModifyScsReachesOutside(UBlueprint *LocalBP, USimpleConstructionScript *LocalSCS,
                             const TArray<TSharedPtr<FJsonValue>> &Ops);
void ApplyModifyScsOperation(UBlueprint *LocalBP,
                             USimpleConstructionScript *LocalSCS,
                             const FString &NormalizedType,
                             const TSharedPtr<FJsonObject> &Op,
                             TSharedPtr<FJsonObject> OpSummary);
void ApplyModifyScsComponentOperation(UBlueprint *LocalBP,
                                      USimpleConstructionScript *LocalSCS,
                                      const FString &NormalizedType,
                                      const TSharedPtr<FJsonObject> &Op,
                                      TSharedPtr<FJsonObject> OpSummary);
void FinalizeModifyScsResponse(const FBlueprintActionContext &Context,
                               FModifyScsState &State,
                               UBlueprint *LocalBP);
UEdGraph *FindOrCreateBlueprintNodeGraph(UBlueprint *BP,
                                         const FString &GraphName);
UEdGraphNode *CreateBlueprintGraphNode(UEdGraph *TargetGraph,
                                       UBlueprint *BP,
                                       const FString &NodeType,
                                       const FString &FunctionName,
                                       const FString &VariableName,
                                       const FString &NodeName,
                                       const FString &TargetClass,
                                       FString &OutErrorMessage,
                                       FString &OutErrorCode,
                                       TSharedPtr<FJsonObject> &OutErrorResult);
void SendBlueprintAddNodeResult(
    UEngineWireSubsystem &Bridge, const FString &RequestId,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
    const FString &RegistryKey, UEdGraph *TargetGraph, UEdGraphNode *NewNode,
    float PosX, float PosY, bool bSaved,
    const FString &NodeName, const FString &FunctionName,
    const FString &VariableName, const FString &MovedNote = FString());
void SendBlueprintAddEventResult(
    UEngineWireSubsystem &Bridge, const FString &RequestId,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket, UBlueprint *BP,
    const FString &RegistryKey, const FName &EventName,
    const FString &FinalType, const TArray<TSharedPtr<FJsonValue>> &Params,
    bool bSaved, const FString &Overrides = FString());
// The event graph page named GraphName, or the main event graph when it is
// empty; null with OutError set when a named page does not exist.
UEdGraph *FindBlueprintEventGraph(UBlueprint *BP, const FString &GraphName,
                                  FString &OutError);
bool McpBlueprintAddEventComponentBound(
    const FBlueprintActionContext &Context, UBlueprint *BP, UEdGraph *EventGraph,
    int32 EventPosX, int32 EventPosY, const FString &RegistryKey,
    const FString &ComponentName, const FString &DelegateEventName,
    const FString &FinalType, const TArray<TSharedPtr<FJsonValue>> &Params,
    bool bAutoPlace = false);
bool McpBlueprintAddEventCustom(
    const FBlueprintActionContext &Context, UBlueprint *BP, UEdGraph *EventGraph,
    int32 EventPosX, int32 EventPosY, const FString &RegistryKey,
    const FString &FinalType, const FString &CustomName,
    const TArray<TSharedPtr<FJsonValue>> &Params, bool bAutoPlace = false);
bool McpBlueprintAddEventStandard(
    const FBlueprintActionContext &Context, UBlueprint *BP, UEdGraph *EventGraph,
    int32 EventPosX, int32 EventPosY, const FString &RegistryKey,
    const FString &FinalType, const TArray<TSharedPtr<FJsonValue>> &Params,
    bool bAutoPlace = false);
// EntryNodeGuid goes out as nodeGuid, ResultNodeGuid (when the function has a
// return node) as resultNodeGuid: build_graph aliases them "$id" and "$id_return".
// OverrideClass names the parent function the new one overrides, as overrides.
void SendBlueprintAddFunctionResult(
    UEngineWireSubsystem &Bridge, const FString &RequestId,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket, UBlueprint *Blueprint,
    const FString &RegistryKey, const FString &FuncName, bool bIsPublic,
    const TArray<TSharedPtr<FJsonValue>> &Inputs,
    const TArray<TSharedPtr<FJsonValue>> &Outputs, bool bSaved,
    const FString &EntryNodeGuid, const FString &ResultNodeGuid,
    const UClass *OverrideClass = nullptr);
// The class declaring the overridable function FuncName names (a widget's OnKeyDown), or null for a new
// function. OutRefusal is set when it is overridden as an event, or the request gave a signature of its own.
UClass *ResolveFunctionOverride(UBlueprint *Blueprint, const FString &FuncName,
                                const TSharedPtr<FJsonObject> &Payload, FString &OutRefusal);
// The guid of a function graph's entry (bEntry) or first return node; empty when none.
FString FunctionTerminatorGuid(const UEdGraph *Graph, bool bEntry);
// Why an existing function does not match the pure, inputs and outputs a request
// gives (only those it gives); empty when it matches.
FString DescribeFunctionSignatureMismatch(const UEdGraph *Graph,
                                          const TSharedPtr<FJsonObject> &Payload);

bool HandleBlueprintModifyScs(const FBlueprintActionContext &Context);
bool HandleBlueprintScsWrappers(const FBlueprintActionContext &Context);
bool HandleBlueprintSetVariableMetadata(const FBlueprintActionContext &Context);
bool HandleBlueprintAddConstructionScript(const FBlueprintActionContext &Context);
bool HandleBlueprintAddVariable(const FBlueprintActionContext &Context);
bool HandleBlueprintSetDefaultLiteral(const FBlueprintActionContext &Context);
bool HandleBlueprintRemoveRenameVariable(const FBlueprintActionContext &Context);
bool HandleBlueprintRetypeReparent(const FBlueprintActionContext &Context);
bool HandleBlueprintVariableFlags(const FBlueprintActionContext &Context);
bool HandleBlueprintAddEvent(const FBlueprintActionContext &Context);
bool HandleBlueprintRemoveEvent(const FBlueprintActionContext &Context);
bool HandleBlueprintAddFunction(const FBlueprintActionContext &Context);
// build_graph member step only (no standalone action): {dispatcherName, parameters}.
bool HandleBlueprintAddEventDispatcher(const FBlueprintActionContext &Context);
bool HandleBlueprintRemoveFunction(const FBlueprintActionContext &Context);
bool HandleBlueprintImplementInterface(const FBlueprintActionContext &Context);
bool HandleBlueprintEditTimeline(const FBlueprintActionContext &Context);
bool HandleBlueprintAddBehaviour(const FBlueprintActionContext &Context);
ENGINEWIRE_API bool HandleBlueprintAddControls(const FBlueprintActionContext &Context);
bool HandleBlueprintAddRespawn(const FBlueprintActionContext &Context);
bool HandleBlueprintAddHealthHud(const FBlueprintActionContext &Context);
bool HandleBlueprintAddCounterHud(const FBlueprintActionContext &Context);
bool HandleBlueprintAddGameOver(const FBlueprintActionContext &Context);
bool HandleBlueprintAddHint(const FBlueprintActionContext &Context);
// compile_wanted_system and audit_wanted_system: the Wanted recipe and its model checker (the GameplayAI pack's
// Domains/Blueprint/Gameplay/Wanted, which registers them).
bool HandleBlueprintWantedSystem(const FBlueprintActionContext &Context);
// compile_digital_twin and audit_digital_twin: MQTT data driving level actors through a written Blueprint (Twin).
bool HandleBlueprintDigitalTwin(const FBlueprintActionContext &Context);
// compile_vertical_slice and audit_vertical_slice: a keys-doors-goals level made into a game by a director (the
// GameplayAI pack's Domains/Blueprint/Slice, which registers them).
bool HandleBlueprintVerticalSlice(const FBlueprintActionContext &Context);
bool HandleBlueprintCompile(const FBlueprintActionContext &Context);
// compile with folder: every Blueprint under it, answered with the ones the compiler or the graph checks flag.
void McpCompileBlueprintFolder(const FBlueprintActionContext &Context, const FString &Folder);
bool HandleBlueprintCreateExists(const FBlueprintActionContext &Context);
// convert_actors_to_blueprint (BlueprintCreation/McpBPConvertActors.cpp).
bool HandleBlueprintConvertActors(const FBlueprintActionContext &Context);
bool HandleBlueprintGet(const FBlueprintActionContext &Context);
bool HandleBlueprintAddNode(const FBlueprintActionContext &Context);
bool HandleBlueprintEnsureProbe(const FBlueprintActionContext &Context);
bool HandleBlueprintSetMetadata(const FBlueprintActionContext &Context);
bool HandleBlueprintStructMakeBreakNodes(const FBlueprintActionContext &Context);
// Sends an FSCSHandlers result as the reply: its success, message and error fields are the reply's.
void SendScsResult(const FBlueprintActionContext &Context, const TSharedPtr<FJsonObject> &Result);
bool HandleScsAddComponent(const FBlueprintActionContext &Context);
bool HandleScsGet(const FBlueprintActionContext &Context);
} // namespace McpBlueprintHandlers
