#include "Domains/Landscape/McpLandscapeLookup.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/ConsoleCommand/McpConsolePrivate.h"

#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Landscape.h"
#include "LandscapeInfo.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "EngineWireSubsystem.h"
#if MCP_HAS_LANDSCAPE_EDIT_LAYER_CONST
#include "LandscapeEditLayer.h"
#endif

namespace McpLandscapeHandlers {
// The landscape's first edit layer: its edit layer object carries the guid where there is one, else FLandscapeLayer.
static FGuid FirstEditLayerGuid(const ALandscape *Landscape) {
#if MCP_HAS_LANDSCAPE_EDIT_LAYER_CONST
  const ULandscapeEditLayerBase *Layer = Landscape->GetEditLayerConst(0);
  return Layer ? Layer->GetGuid() : FGuid();
#elif MCP_HAS_LANDSCAPE_GET_LAYER_CONST
  const FLandscapeLayer *Layer = Landscape->GetLayerConst(0);
  return Layer ? Layer->Guid : FGuid();
#else
  const FLandscapeLayer *Layer = Landscape->GetLayer(0);
  return Layer ? Layer->Guid : FGuid();
#endif
}

FGuid LandscapeWriteLayer(const ALandscape *Landscape) {
  const FGuid Editing = Landscape->GetEditingLayer();
  return Editing.IsValid() ? Editing : FirstEditLayerGuid(Landscape);
}

FMcpLandscapeEditScope::FMcpLandscapeEditScope(ALandscape *InLandscape, const TCHAR *Title, bool bInDeferMerge)
    : Transaction(MakeUnique<FMcpScopedEditorTransaction>(FText::FromString(Title), EMcpMutationDurability::EditorStateOnly,
                                                          TArray<UObject *>{InLandscape})),
      Landscape(InLandscape), bDeferMerge(bInDeferMerge) {
  Landscape->Modify();
  bLayered = MCP_LANDSCAPE_HAS_LAYERS_CONTENT(Landscape);
  if (bLayered) {
    PreviousLayer = Landscape->GetEditingLayer();
    Landscape->SetEditingLayer(LandscapeWriteLayer(Landscape));
  }
}

FMcpLandscapeEditScope::~FMcpLandscapeEditScope() {
  if (bLayered) {
    Landscape->SetEditingLayer(PreviousLayer);
  }
  // The undo step holds the layer textures; the merge rebuilds what renders and collides from them, outside it.
  Transaction.Reset();
  if (bLayered && !bDeferMerge && FApp::CanEverRender()) {
    Landscape->ForceUpdateLayersContent();
  }
}

FString LandscapeUnmergedNote(const ALandscape *Landscape, const TCHAR *Kept) {
  // The engine's console command (5.0 has none) merges all of a landscape it names by label, and with no label every
  // landscape. The label is named only where console_command takes it: whitespace would split it into two names, and a
  // separator or a blocked word would get the command refused (COMMAND_BLOCKED).
  FString Merge = TEXT("the next edit of this landscape merges the parts that edit touches");
  if (IConsoleManager::Get().FindConsoleObject(TEXT("landscape.ForceLayersFullUpdate"))) {
    const FString Label = Landscape->GetActorLabel();
    bool bNameIt = !Label.IsEmpty() && !ConsoleCommandSecurity::IsBlockedCommand(TEXT("landscape.ForceLayersFullUpdate ") + Label);
    for (const TCHAR Ch : Label) {
      bNameIt &= !FChar::IsWhitespace(Ch);
    }
    Merge = FString::Printf(TEXT("the console command landscape.ForceLayersFullUpdate%s (system_control console_command) "
                                 "merges all of it"),
                            *(bNameIt ? TEXT(" ") + Label : FString()));
  }
  return FString::Printf(
      TEXT("This editor does not render (-nullrhi), so the landscape's edit layers were not merged. %s, but the terrain "
           "that is drawn, collides and is read back (export_heightmap) stays as it was, here and in any editor, until an "
           "editor that renders merges the layers, which opening the level does not always do. There %s."),
      Kept, *Merge);
}

void FMcpLandscapeEditScope::DescribeInto(const TSharedPtr<FJsonObject> &Result) const {
  Transaction->DescribeInto(Result);
  if (bLayered && !FApp::CanEverRender()) {
    Result->SetBoolField(TEXT("terrainMerged"), false);
    McpHandlerUtils::AppendWarning(
        Result, LandscapeUnmergedNote(Landscape, TEXT("The edit is in the edit layer it wrote (saving the level keeps it)")));
  }
}

// The editor world's landscape labelled Name, or whose package or object path is Path; with neither, the only one the
// caller may touch (more than one: null, and OutAmbiguous names them). A label names a landscape in any level: a
// path-restricted caller's stays in a level inside its prefixes, whatever path it also sent. A level that is not open
// is never loaded to look.
static ALandscape *FindLandscapeBy(const FString &Name, const FString &Path, FString *OutAmbiguous = nullptr) {
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  if (!World) {
    return nullptr;
  }
  if (Name.IsEmpty() && Path.IsEmpty()) {
    TArray<ALandscape *> Permitted;
    for (TActorIterator<ALandscape> It(World); It; ++It) {
      if (*It && McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) {
        Permitted.Add(*It);
      }
    }
    if (Permitted.Num() > 1) {
      if (OutAmbiguous) {
        TArray<FString> Labels;
        for (const ALandscape *Landscape : Permitted) {
          Labels.Add(Landscape->GetActorLabel());
        }
        *OutAmbiguous = FString::Printf(TEXT("The level has %d landscapes (%s); name one with landscapeName, landscapePath or "
                                             "landscapeActorPath. Nothing was changed."),
                                        Permitted.Num(), *FString::Join(Labels, TEXT(", ")));
      }
      return nullptr;
    }
    return Permitted.IsEmpty() ? nullptr : Permitted[0];
  }
  for (TActorIterator<ALandscape> It(World); It; ++It) {
    ALandscape *Landscape = *It;
    if (!Landscape || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Landscape)) {
      continue;
    }
    if ((!Name.IsEmpty() && Landscape->GetActorLabel().Equals(Name, ESearchCase::IgnoreCase)) ||
        (!Path.IsEmpty() && ((Landscape->GetPackage() && Landscape->GetPackage()->GetPathName().Equals(Path, ESearchCase::IgnoreCase)) ||
                             Landscape->GetPathName().Equals(Path, ESearchCase::IgnoreCase)))) {
      return Landscape;
    }
  }
  return nullptr;
}

ALandscape *ResolveLandscapeOrReply(UEngineWireSubsystem &Bridge,
                                    const FString &RequestId,
                                    const TSharedPtr<FJsonObject> &Payload,
                                    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
                                    ULandscapeInfo **OutInfo) {
  FString LandscapePath = GetJsonStringField(Payload, TEXT("landscapePath"));
  const FString LandscapeName = GetJsonStringField(Payload, TEXT("landscapeName"));
  // The actor's object path (what create_landscape and the spline actions return); declared
  // by the landscape edit actions but never read, so a call naming only it found nothing.
  const FString ActorPath = GetJsonStringField(Payload, TEXT("landscapeActorPath"));
  if (!LandscapePath.IsEmpty()) {
    const FString SafePath = SanitizeProjectRelativePath(LandscapePath);
    if (SafePath.IsEmpty()) {
      Bridge.SendAutomationError(
          RequestingSocket, RequestId,
          McpPathRefusalMessage(TEXT("landscape path"), LandscapePath),
          TEXT("SECURITY_VIOLATION"));
      return nullptr;
    }
    LandscapePath = SafePath;
  }
  FString Ambiguous;
  ALandscape *Landscape = FindLandscapeBy(LandscapeName, LandscapePath.IsEmpty() ? ActorPath : LandscapePath, &Ambiguous);
  if (!Landscape && !Ambiguous.IsEmpty()) {
    Bridge.SendAutomationError(RequestingSocket, RequestId, Ambiguous, TEXT("LANDSCAPE_AMBIGUOUS"));
    return nullptr;
  }
  if (!Landscape) {
    Bridge.SendAutomationError(
        RequestingSocket, RequestId,
        LandscapeName.IsEmpty()
            ? FString::Printf(TEXT("Landscape not found at path: %s"), *(LandscapePath.IsEmpty() ? ActorPath : LandscapePath))
            : FString::Printf(TEXT("Landscape '%s' not found (path: %s)"), *LandscapeName, *LandscapePath),
        TEXT("LANDSCAPE_NOT_FOUND"));
    return nullptr;
  }
  if (OutInfo) {
    *OutInfo = Landscape->GetLandscapeInfo();
  }
  if (OutInfo && !*OutInfo) {
    Bridge.SendAutomationError(RequestingSocket, RequestId,
                               TEXT("Landscape has no info"),
                               TEXT("INVALID_LANDSCAPE"));
    return nullptr;
  }
  return Landscape;
}

ALandscape *McpFindLandscape(const TSharedPtr<FJsonObject> &Payload, FString *OutAmbiguous) {
  const FString LandscapeName = GetJsonStringField(Payload, TEXT("landscapeName"));
  FString LandscapePath = McpGetFirstStringField(Payload, {TEXT("landscapePath"), TEXT("landscapeActorPath")});
  LandscapePath.TrimStartAndEndInline();
  if (!LandscapePath.IsEmpty()) {
    LandscapePath = McpRootedContentPath(LandscapePath);
    if (LandscapePath.IsEmpty()) {
      return nullptr; // a relative path outside the caller's paths names no landscape it may reach, not one by name
    }
  }
  return FindLandscapeBy(LandscapeName, LandscapePath, OutAmbiguous);
}
}
