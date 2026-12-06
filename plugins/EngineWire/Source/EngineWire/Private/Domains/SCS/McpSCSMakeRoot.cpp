#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/SCS/McpSCSHandlers.h"
#include "Domains/SCS/McpSCSSupport.h"

#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Components/SceneComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/Engine.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "ScopedTransaction.h"
#include "SubobjectDataSubsystem.h"

// The editor's "Make New Root": the named part becomes the actor's root and the old root hangs under it. A reparent
// could not do it (the old root moved under its own child is a cycle), so a Blueprint whose first part was a mesh kept
// that mesh as its root, and moving the mesh in the graph moved the whole actor.
TSharedPtr<FJsonObject> FSCSHandlers::MakeSCSRoot(const FString &BlueprintPath, const FString &ComponentName) {
  TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
  UBlueprint *Blueprint = McpSCSHandlers::LoadScsBlueprint(BlueprintPath, Result);
  if (!Blueprint) {
    return Result;
  }
  USimpleConstructionScript *SCS = Blueprint->SimpleConstructionScript;
  USCS_Node *Node = FindScsNodeByName(SCS, ComponentName);
  if (!Node) {
    return McpSCSHandlers::SCSFail(Result, FString::Printf(TEXT("Component not found: %s"), *ComponentName), TEXT("SCS_COMPONENT_NOT_FOUND"));
  }
  if (!Cast<USceneComponent>(Node->ComponentTemplate)) {
    return McpSCSHandlers::SCSFail(Result, FString::Printf(TEXT("%s is no scene component, so it has no transform to be a root."), *ComponentName),
                   TEXT("NOT_SCENE_COMPONENT"));
  }
  // A node at the top of the SCS of an actor whose root is native (a Character's capsule) is no root of the actor.
  if (McpSCSHandlers::SCSRootAliasNode(SCS) == Node) {
    Result->SetBoolField(TEXT("success"), true);
    Result->SetStringField(TEXT("message"), FString::Printf(TEXT("%s is already the root; no changes made"), *ComponentName));
    McpSCSHandlers::AddSCSNodeVerification(Result, SCS, Node);
    return Result;
  }
  USubobjectDataSubsystem *Subsystem = GEngine ? GEngine->GetEngineSubsystem<USubobjectDataSubsystem>() : nullptr;
  TArray<FSubobjectDataHandle> Handles;
  if (Subsystem) {
    Subsystem->K2_GatherSubobjectDataForBlueprint(Blueprint, Handles);
  }
  const FSubobjectDataHandle *Dropped = Handles.FindByPredicate([Node](const FSubobjectDataHandle &Each) {
    return Each.GetData() && !Each.GetData()->IsInheritedComponent() && Each.GetData()->GetVariableName() == Node->GetVariableName();
  });
  const FSubobjectDataHandle Root = Handles.Num() > 0 && Subsystem ? Subsystem->FindSceneRootForSubobject(Handles[0]) : FSubobjectDataHandle();
  const FSubobjectData *RootData = Root.GetData();
  // The engine asserts on a root it may not move: one the parent class or a parent Blueprint made.
  USCS_Node *RootNode = RootData ? FindScsNodeByName(SCS, RootData->GetVariableName().ToString()) : nullptr;
  if (!Dropped || !RootNode || RootData->IsInheritedComponent() || RootData->IsNativeComponent() ||
      !(RootData->IsDefaultSceneRoot() || RootData->CanReparent())) {
    return McpSCSHandlers::SCSFail(Result, FString::Printf(TEXT("The root of %s is inherited (made by its parent class or a parent Blueprint), so %s "
                                                "cannot replace it; attach %s under it instead."),
                                           *Blueprint->GetName(), *ComponentName, *ComponentName),
                   TEXT("ROOT_INHERITED"));
  }
  const FString OldRoot = McpSCSHandlers::GetSCSNodeName(RootNode);
  {
    // One undo step, as the editor's Make New Root takes: the Blueprint, its construction script and both nodes are
    // recorded before the swap. It closes before the compile and save below.
    const FScopedTransaction Transaction(FText::FromString(TEXT("Make New Root")));
    Blueprint->Modify();
    SCS->Modify();
    Node->Modify();
    RootNode->Modify();
    Subsystem->MakeNewSceneRoot(Handles[0], *Dropped, Blueprint);
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
  }
  bool bCompiled = false;
  bool bSaved = false;
  FinalizeBlueprintSCSChange(Blueprint, bCompiled, bSaved);
  USCS_Node *Verified = FindScsNodeByName(SCS, ComponentName);
  if (!Verified || McpSCSHandlers::SCSRootAliasNode(SCS) != Verified) {
    return McpSCSHandlers::SCSFail(Result, FString::Printf(TEXT("Verification failed: %s is not the root after the change"), *ComponentName),
                   TEXT("SCS_REPARENT_VERIFICATION_FAILED"));
  }
  Result->SetBoolField(TEXT("success"), true);
  Result->SetStringField(TEXT("message"), FString::Printf(TEXT("%s is the root; %s now hangs under it"), *ComponentName, *OldRoot));
  Result->SetStringField(TEXT("previousRoot"), OldRoot);
  Result->SetBoolField(TEXT("compiled"), bCompiled);
  Result->SetBoolField(TEXT("saved"), bSaved);
  McpSCSHandlers::AddSCSNodeVerification(Result, SCS, Verified);
  McpHandlerUtils::AddVerification(Result, Blueprint);
  return Result;
}
