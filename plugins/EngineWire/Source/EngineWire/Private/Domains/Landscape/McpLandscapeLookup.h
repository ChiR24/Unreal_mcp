#pragma once

#include "CoreMinimal.h"

class ALandscape;
class FJsonObject;
class FMcpBridgeWebSocket;
class FMcpScopedEditorTransaction;
class ULandscapeInfo;
class UEngineWireSubsystem;

namespace McpLandscapeHandlers {
// The landscape the payload names by landscapeName (actor label), landscapePath (package) or landscapeActorPath
// (object path), else the only landscape in the level the caller may touch. Replies and returns null when the path
// is unsafe, nothing matches, no selector is sent and the caller may touch more than one landscape
// (LANDSCAPE_AMBIGUOUS: a misspelled selector field used to edit the first one), or OutInfo is requested and the
// landscape has no LandscapeInfo.
ENGINEWIRE_API ALandscape *ResolveLandscapeOrReply(UEngineWireSubsystem &Bridge,
                                    const FString &RequestId,
                                    const TSharedPtr<FJsonObject> &Payload,
                                    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
                                    ULandscapeInfo **OutInfo = nullptr);

// The landscape a build_environment action names: by label (landscapeName) or by package or object path
// (landscapePath, landscapeActorPath), else the only landscape in the level the caller may touch.
// Null when nothing matches; unlike ResolveLandscapeOrReply it sends no reply. With no selector and more than one
// landscape the caller may touch, OutAmbiguous (when given) says so and names them.
ALandscape *McpFindLandscape(const TSharedPtr<FJsonObject> &Payload, FString *OutAmbiguous = nullptr);

// A height or paint edit made through FLandscapeEditDataInterface, done as the editor's own tools do it. With edit
// layers (every landscape from 5.6, most before) heights and paint live in a layer that a merge turns into what renders
// and collides; an edit that named no layer was never drawn or collided with, and the next merge wrote over it. The
// edit goes to the layer being edited, else the first, in one undo step, and the layers merge when the scope closes
// (on a later editor tick with bDeferMerge). Construct it before the FLandscapeEditDataInterface: the interface then
// reads and writes that layer, and is flushed before the merge.
// The edit layer an edit writes: the one being edited, else the first (an invalid guid without edit layers).
ENGINEWIRE_API FGuid LandscapeWriteLayer(const ALandscape *Landscape);

// Why an edit of Landscape's edit layers did not reach its terrain in an editor that does not render (-nullrhi): the
// merge runs on the GPU, opening the level later need not run it, and an editor that renders runs it on request. Kept
// is the sentence's start: what the edit left for that merge.
ENGINEWIRE_API FString LandscapeUnmergedNote(const ALandscape *Landscape, const TCHAR *Kept);

class ENGINEWIRE_API FMcpLandscapeEditScope {
public:
  FMcpLandscapeEditScope(ALandscape *InLandscape, const TCHAR *Title, bool bInDeferMerge);
  ~FMcpLandscapeEditScope();
  FMcpLandscapeEditScope(const FMcpLandscapeEditScope &) = delete;
  FMcpLandscapeEditScope &operator=(const FMcpLandscapeEditScope &) = delete;
  // The reply's undo block; in an editor that does not render, terrainMerged false and a warning: the layers were not
  // merged, so what is drawn, collides and is read back does not show the edit yet.
  void DescribeInto(const TSharedPtr<FJsonObject> &Result) const;

private:
  TUniquePtr<FMcpScopedEditorTransaction> Transaction;
  ALandscape *Landscape = nullptr;
  FGuid PreviousLayer;
  bool bLayered = false;
  bool bDeferMerge = false;
};
}
