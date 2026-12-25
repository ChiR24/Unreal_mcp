#pragma once

#include "CoreMinimal.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Properties/McpComponentLookup.h"
#include "Foundation/Diagnostics/McpSlowPhase.h"
#include "Foundation/McpOwnTransaction.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Logging/TokenizedMessage.h"
#include "RenderingThread.h"
#include "Safety/McpMissingReferences.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

// Every Blueprint compile the plugin runs (a Control Rig and a copy made by the
// same call aside: nothing placed is an instance of either). Flushing around
// compilation avoids automation-triggered Slate/render-thread races observed on
// UE 5.7 D3D12.
// The compile re-instances the Blueprint's placed actors (its children's too),
// and their skeletal meshes came back with every bone at identity: each part of
// a character drawn at the actor's origin until the world ticked, which an
// editor kept minimized never does, so every capture of the level showed it.
// Each mesh is initialised again as an edited component is (InitAnim, the
// editor's own remedy after re-instancing), in the editor world only: a Play
// world poses its own. Nothing is dirtied and no undo step is recorded.
static inline void McpCompileBlueprint(UBlueprint *Blueprint, FCompilerResultsLog *Results = nullptr,
                                       EBlueprintCompileOptions Options = EBlueprintCompileOptions::SkipGarbageCollection) {
  // A step handed over for the request ends before the compile, and the next begins after it (FMcpOwnTransaction).
  const FMcpOwnTransaction::FPause StepPause;
  const FMcpSlowPhase Timed(TEXT("compiling ") + Blueprint->GetName(), 0.2);
  FlushRenderingCommands();
  FKismetEditorUtilities::CompileBlueprint(Blueprint, Options, Results);
  FlushRenderingCommands();
  // A path nothing answers to compiles cleanly and loads as nothing in Play: the compiling call says so in its warnings.
  McpWarnMissingReferences(Blueprint, EMcpMissingReferenceCheck::Compile);

  UClass *Class = Blueprint->GeneratedClass.Get();
  UWorld *World = McpHandlerUtils::GetEditorWorldUnheld();
  if (!Class || !World || !Class->IsChildOf(AActor::StaticClass())) {
    return;
  }
  for (TActorIterator<AActor> It(World, Class); It; ++It) {
    TInlineComponentArray<USkeletalMeshComponent *> Meshes(*It);
    // A mesh that copies another's pose (a face following its body) copies it
    // as it is posed: with several, the second pass reads what the first posed.
    const int32 Passes = Meshes.Num() > 1 ? 2 : 1;
    for (int32 Pass = 0; Pass < Passes; ++Pass) {
      for (USkeletalMeshComponent *Mesh : Meshes) {
        McpRefreshComponentAfterEdit(Mesh);
      }
    }
  }
}

// OutError, when given, receives the compiler's first error, so a refusal can
// say why instead of guessing.
static inline bool McpSafeCompileBlueprint(UBlueprint *Blueprint, FString *OutError = nullptr) {
  if (!Blueprint)
    return false;

  FCompilerResultsLog Results;
  McpCompileBlueprint(Blueprint, OutError ? &Results : nullptr);

  for (const TSharedRef<FTokenizedMessage> &Message : Results.Messages) {
    if (OutError && Message->GetSeverity() == EMessageSeverity::Error) {
      *OutError = Message->ToText().ToString();
      break;
    }
  }

  return Blueprint->Status == EBlueprintStatus::BS_UpToDate ||
         Blueprint->Status == EBlueprintStatus::BS_UpToDateWithWarnings;
}

// Adds Interface as the editor's Interfaces list does. One already there that it extends gives way to it, its events and
// graphs kept: with both, the compiler makes what they share twice ("more than one function with the same name").
static inline bool McpImplementInterface(UBlueprint *Blueprint, UClass *Interface) {
  for (FBPInterfaceDescription &Description : Blueprint->ImplementedInterfaces) {
    if (Description.Interface && Interface->IsChildOf(Description.Interface)) {
      Blueprint->Modify();
      Description.Interface = Interface;
      FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
      return true;
    }
  }
  return FBlueprintEditorUtils::ImplementNewInterface(Blueprint, MCP_CLASS_ID(Interface));
}
