#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPSoundCheck.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPGraphChecks.h"
#include "Core/Journal/McpChangeJournal.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Foundation/BridgeHelpers/Reflection/McpEnumName.h"

#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Components/ActorComponent.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "UObject/UObjectIterator.h"
#include "Logging/TokenizedMessage.h"
#include "RenderingThread.h"

// A compile that fails is the one result a caller most needs the detail of, and
// "see the editor's Compiler Results" is not reachable from an automation
// client. The compiler already hands the reason back through
// FCompilerResultsLog; this captures it so the refusal names the broken node.
// Graph mutations use the same capture to answer "does this blueprint still
// compile?" at the moment of the edit, instead of letting a broken graph stay
// silent until someone presses Play.

inline FString McpBlueprintStatusName(EBlueprintStatus Status) {
  return McpEnumName(Status).RightChop(3); // "BS_UpToDate" -> "UpToDate"
}

// Whether the editor's undo history still references an instance of a class a compile replaced (or an object inside
// one) or an object of a running play session; OutHeld names the first one found. Foundation/Blueprint/McpBlueprintUndoHistory.cpp.
bool McpUndoHistoryHoldsStale(FString &OutHeld);

// Of what a check finds in the thing Key names, what its last check in another request had not: that was told then. Told at every
// edit, whatever it edited, one was read past thirteen times.
inline TArray<FString> McpNewFindings(const FString &Key, const TArray<FString> &Findings) {
  struct FTold { FString Request; TArray<FString> Before, Now; };
  static TMap<FString, FTold> Of;
  const FString Request = McpChangeJournal::CurrentRequest();
  FTold &Told = Of.FindOrAdd(Key);
  if (Told.Request != Request || Request.IsEmpty()) {
    Told.Before = MoveTemp(Told.Now);
  }
  Told.Request = Request;
  Told.Now = Findings;
  const TArray<FString> New = Findings.FilterByPredicate([&Told](const FString &Each) { return !Told.Before.Contains(Each); });
  if (Findings.Num() == 0) {
    Of.Remove(Key);
  }
  return New;
}
// Of what the checks below find in a Blueprint; what was told stays in diagnostics.
inline TArray<FString> McpNewFindings(const UBlueprint *Blueprint, const TArray<FString> &Findings) {
  return McpNewFindings(Blueprint->GetPathName(), Findings);
}

// Compiles and fills Out with compilerStatus/compiled/errorCount/warningCount
// and a `diagnostics` array of { severity, message }. OutFirstError receives the
// first error text so a caller can put it straight into a refusal message.
inline bool McpCompileBlueprintWithDiagnostics(
    UBlueprint *Blueprint, const TSharedPtr<FJsonObject> &Out,
    FString &OutFirstError, int32 MaxDiagnostics = 12) {
  if (!Blueprint) {
    return false;
  }
  FCompilerResultsLog Results;
  Results.bSilentMode = true;
  Results.bLogInfoOnly = false;
  McpCompileBlueprint(Blueprint, &Results);

  TArray<TSharedPtr<FJsonValue>> Diagnostics;
  int32 DiagnosticsOmitted = 0;
  for (const TSharedRef<FTokenizedMessage> &Message : Results.Messages) {
    const EMessageSeverity::Type Severity = Message->GetSeverity();
    const bool bIsError = Severity == EMessageSeverity::Error;
    const bool bIsWarning = Severity == EMessageSeverity::Warning;
    if (!bIsError && !bIsWarning) {
      continue;
    }
    const FString Text = Message->ToText().ToString();
    if (bIsError && OutFirstError.IsEmpty()) {
      OutFirstError = Text;
    }
    if (Diagnostics.Num() >= MaxDiagnostics) {
      ++DiagnosticsOmitted; // reported as diagnosticsOmitted
      continue;
    }
    TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
    Entry->SetStringField(TEXT("severity"),
                          bIsError ? TEXT("error") : TEXT("warning"));
    Entry->SetStringField(TEXT("message"), Text);
    Diagnostics.Add(MakeShared<FJsonValueObject>(Entry));
  }

  const bool bCompiled = Blueprint->Status == BS_UpToDate ||
                         Blueprint->Status == BS_UpToDateWithWarnings;

  // CompileBlueprint regenerates the class without dirtying the package, so a
  // caller who edits a graph and then runs control_editor.save_all is told
  // "0 dirty" while the asset on disk still holds the PREVIOUS bytecode -- the
  // edit is lost when the editor closes. Every graph edit funnels through this
  // helper, so marking it here covers all of them, not just the compile action.
  if (bCompiled) {
    if (UPackage *Package = Blueprint->GetOutermost()) {
      Package->SetDirtyFlag(true);
    }
  }

  // Compiling reinstances every live instance, and the replaced ones are garbage the moment the new class exists.
  // Whatever the undo history references it keeps alive, and with it everything that object points at: the crash
  // this guards against was a widget of a REINST_ class in the history holding its play world, which the game's first
  // OpenLevel then found leaked ("Fatal World Leaks"), many calls after the compile. The engine moves its undo history
  // onto the new instances as it reinstances them, so the history is cleared only when it still holds a replaced
  // instance (or something inside one) or an object of a running play session; clearing it on every compile of a
  // Blueprint with live instances took every editor user's undo history with it.
  FString StaleHeld;
  const bool bUndoBufferReset = McpUndoHistoryHoldsStale(StaleHeld);
  if (bUndoBufferReset) {
    GEditor->Trans->Reset(NSLOCTEXT("EngineWire", "McpCompiledBlueprint",
                                    "Compiled Blueprint (automation)"));
  }

  if (Out.IsValid()) {
    // Why is the comment above: the same 230 characters on nearly every graph edit's reply only repeated it.
    if (bUndoBufferReset) {
      Out->SetBoolField(TEXT("undoBufferReset"), true);
      // An undo step the edit recorded went with the buffer: an `undo` block still saying undoable true beside this
      // flag told the caller to undo something that no longer exists.
      if (Out->HasTypedField<EJson::Object>(TEXT("undo"))) {
        const TSharedPtr<FJsonObject> Undo = MakeShared<FJsonObject>();
        Undo->SetBoolField(TEXT("undoable"), false);
        Undo->SetStringField(TEXT("reasonCode"), TEXT("UNDO_CLEARED_BY_COMPILE"));
        Undo->SetStringField(TEXT("reason"),
                             FString::Printf(TEXT("The compile after this edit cleared the editor's undo history: it held "
                                                  "%s, which would keep a replaced or play-session object alive and "
                                                  "crash the editor at the next full garbage collection."),
                                             *StaleHeld));
        Out->SetObjectField(TEXT("undo"), Undo);
      }
    }
    Out->SetBoolField(TEXT("compiled"), bCompiled);
    Out->SetStringField(TEXT("compilerStatus"),
                        McpBlueprintStatusName(Blueprint->Status));
    Out->SetNumberField(TEXT("errorCount"), Results.NumErrors);
    Out->SetNumberField(TEXT("warningCount"), Results.NumWarnings);
    const int32 FirstCheck = Diagnostics.Num();
    McpAddSoundNodeWarnings(Blueprint, Diagnostics);
    McpAddStaleReadWarnings(Blueprint, Diagnostics);
    McpAddRandomReadWarnings(Blueprint, Diagnostics);
    McpAddTimerNameWarnings(Blueprint, Diagnostics);
    McpAddLoopLatentWarnings(Blueprint, Diagnostics);
    McpAddTickRestartWarnings(Blueprint, Diagnostics);
    McpAddWaitRereadWarnings(Blueprint, Diagnostics);
    // The compiler's messages and the checks' findings, the first MaxDiagnostics of them; the rest are counted.
    if (Diagnostics.Num() > MaxDiagnostics) {
      DiagnosticsOmitted += Diagnostics.Num() - MaxDiagnostics;
      Diagnostics.SetNum(MaxDiagnostics);
    }
    if (Diagnostics.Num() > 0) {
      Out->SetArrayField(TEXT("diagnostics"), Diagnostics);
    }
    if (DiagnosticsOmitted > 0) {
      Out->SetNumberField(TEXT("diagnosticsOmitted"), DiagnosticsOmitted);
    }
    // These checks find what the compiler accepts, so a reply that only says it compiled reads as all is well: the
    // receipt carries the result's warnings. The compiler's own warnings go with them: "DoesSaveGameExist was
    // pruned because its Exec pin is not connected" (a node that never runs) sat only in diagnostics.
    TArray<FString> Findings;
    for (int32 Index = 0; Index < Diagnostics.Num(); ++Index) {
      const TSharedPtr<FJsonObject> Entry = Diagnostics[Index]->AsObject();
      if (Index >= FirstCheck) {
        Findings.Add(Entry->GetStringField(TEXT("message")));
      } else if (Entry->GetStringField(TEXT("severity")) == TEXT("warning")) {
        McpHandlerUtils::AppendWarning(Out, Entry->GetStringField(TEXT("message")));
      }
    }
    for (const FString &Finding : McpNewFindings(Blueprint, Findings)) {
      McpHandlerUtils::AppendWarning(Out, Finding);
    }
  }
  return bCompiled;
}

// The variables a Blueprint class declares (its own and its Blueprint parents', Blueprint-visible),
// so a refusal for a name that missed can name the ones that exist. Components are left out: they
// are reached as Component.Property, not as variables. "none" when the class declares none.
inline FString McpBlueprintVariableList(const UClass *Class) {
  TArray<FString> Names;
  if (!Class) {
    return TEXT("none");
  }
  for (TFieldIterator<FProperty> It(Class); It; ++It) {
    const FObjectProperty *Object = CastField<FObjectProperty>(*It);
    if (Cast<UBlueprintGeneratedClass>(It->GetOwnerClass()) && It->HasAnyPropertyFlags(CPF_BlueprintVisible) &&
        !(Object && Object->PropertyClass && Object->PropertyClass->IsChildOf(UActorComponent::StaticClass())))
      Names.Add(It->GetName());
  }
  return Names.Num() > 0 ? FString::Join(Names, TEXT(", ")) : FString(TEXT("none"));
}

