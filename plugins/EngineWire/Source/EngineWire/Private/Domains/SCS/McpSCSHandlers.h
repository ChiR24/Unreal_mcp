#pragma once

#include "CoreGlobals.h"
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Foundation/McpOwnTransaction.h"
#include "ScopedTransaction.h"
namespace McpScsPropagate { struct FDefaults; }

// One undo step for an edit of a Blueprint's components, as the Blueprint editor records one. It opens before the edit
// (an inherited component's override is made while its template is looked up) and Close() ends it before the compile,
// which must not run inside a step. One still open when its handler returns was an edit refused on the way: it is
// cancelled and leaves no step. Without one the edit left no step at all: undo took back the call before it, and a
// failed script's rollback left the edit in place.
// Inside a step another handler has open (the coplanar fix moves a Blueprint's part inside its own, and compiles
// there) it opens none and records nothing: cancelling a nested step cancels the whole of the one around it, and a
// placed actor recorded in a step still open when its Blueprint is compiled is replaced under its record, so undoing
// that step took the actor out of the level.
struct FMcpScsEditStep {
  // True (TGuardValue) while a call sets values on the component it has just added: undoing the add takes the template
  // and every value on it back, so those edits open no step of their own and one undo still takes the whole add back.
  static bool bWithinAdd;
  // True while a step of this file is open, one that ends before the compile: what the edit changes is recorded then.
  static bool bOwnStepOpen;
  explicit FMcpScsEditStep(const TCHAR *Title)
      : Transaction(bWithinAdd || GUndo ? nullptr : MakeUnique<FScopedTransaction>(FText::FromString(Title))) {
    bOwnStepOpen = bOwnStepOpen || Transaction.IsValid();
  }
  ~FMcpScsEditStep() {
    if (Transaction) {
      Transaction->Cancel();
      bOwnStepOpen = false;
    }
  }
  // Records a component template before it changes. A template is not transactional until an editor makes it so (the
  // Blueprint editor sets the flag as it opens its own step), and Modify() records nothing without it. Nothing is marked
  // dirty here: the edit may still be refused, and one that is made marks the Blueprint modified itself.
  static void Record(UObject *Template) {
    if (bOwnStepOpen) {
      FMcpOwnTransaction::Record(Template);
    }
  }
  void Close() {
    bOwnStepOpen = bOwnStepOpen && !Transaction.IsValid();
    Transaction.Reset();
  }

private:
  TUniquePtr<FScopedTransaction> Transaction;
};

// The step a batch of component operations has open. An operation that compiles (an added component, for operations of
// another kind after it) ends the step so far before the compile and begins the next after it, so a batch leaves one
// step more than it has such operations, which one undo of the tool takes back together.
struct FMcpScsBatchStep {
  // Blueprint is recorded in every step (nothing is marked dirty by that), so undoing any of them names it as needing
  // a compile: the step after an added component moved and configured it, and the first undo said nothing of that.
  static void Begin(UBlueprint *Blueprint) {
    if (!GUndo) {
      Open() = MakeUnique<FScopedTransaction>(FText::FromString(TEXT("Edit Components")));
      FMcpScsEditStep::bOwnStepOpen = true;
      FMcpOwnTransaction::Record(Blueprint);
    }
  }
  static void End() {
    FMcpScsEditStep::bOwnStepOpen = FMcpScsEditStep::bOwnStepOpen && !Open().IsValid();
    Open().Reset();
  }

private:
  static TUniquePtr<FScopedTransaction> &Open() {
    static TUniquePtr<FScopedTransaction> Step;
    return Step;
  }
};

class FSCSHandlers {
public:
  // Whether FinalizeBlueprintSCSChange saves; a dispatcher holds it to the payload's save for the call (TGuardValue).
  static bool bSaveScsChanges;
  static void FinalizeBlueprintSCSChange(UBlueprint *Blueprint,
                                         bool &bOutCompiled, bool &bOutSaved);
  // FinalizeBlueprintSCSChange for a template edit Defaults captured: the new defaults pushed to placed copies before
  // and after the compile (which re-creates them), and the copies that took them written to Result as instancesUpdated
  // and updatedInstances when there are any. Step, the edit's undo step, ends once the first push is in it and before
  // the compile; a copy written after the compile is a step of its own.
  static void FinalizeTemplateEdit(UBlueprint *Blueprint, const McpScsPropagate::FDefaults &Defaults, FMcpScsEditStep &Step,
                                   const TSharedPtr<FJsonObject> &Result, bool &bOutCompiled, bool &bOutSaved);

  static TSharedPtr<FJsonObject>
  AddSCSComponent(const FString &BlueprintPath, const FString &ComponentClass,
                  const FString &ComponentName,
                  const FString &ParentComponentName,
                  const FString &MeshPath = FString(),
                  const FString &MaterialPath = FString());

  static TSharedPtr<FJsonObject>
  RemoveSCSComponent(const FString &BlueprintPath,
                     const FString &ComponentName);

  static TSharedPtr<FJsonObject>
  RemoveSCSComponents(const FString &BlueprintPath,
                      const TArray<FString> &ComponentNames);

  static TSharedPtr<FJsonObject>
  ReparentSCSComponent(const FString &BlueprintPath,
                       const FString &ComponentName,
                       const FString &NewParentName);

  // McpSCSMakeRoot.cpp: the part becomes the actor's root, the old root under it (the editor's Make New Root).
  static TSharedPtr<FJsonObject> MakeSCSRoot(const FString &BlueprintPath, const FString &ComponentName);

  static TSharedPtr<FJsonObject>
  SetSCSComponentTransform(const FString &BlueprintPath,
                           const FString &ComponentName,
                           const TSharedPtr<FJsonObject> &TransformData);

  static TSharedPtr<FJsonObject> SetSCSComponentProperty(
      const FString &BlueprintPath, const FString &ComponentName,
      const FString &PropertyName, const TSharedPtr<FJsonValue> &PropertyValue);
};
