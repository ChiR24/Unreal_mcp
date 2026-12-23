// McpSeqOpen.cpp — the cutscenes calls have open in Sequencer.
//
// An open Sequencer holds the level's actors at its playhead and, by the editor's own default (Auto Bind to PIE), takes
// hold of the running game's as well: a moment held for a picture stood on the actors in every Play that followed, and in
// every read after it. So a Play a call starts closes them first (McpPlaySession::RequestSession). One a person opened stays.

#include "Domains/Sequence/McpSeqEditorSupport.h"
#include "ILevelSequenceEditorToolkit.h"

namespace McpSequence {
namespace {
struct FOpenedByCall {
  TWeakObjectPtr<ULevelSequence> Sequence;
  TWeakPtr<ISequencer> Sequencer; // closed and opened again by a person, it is another one
};
TArray<FOpenedByCall> OpenedByCalls;

UAssetEditorSubsystem *AssetEditorsForSequences() {
  return GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
}
}

TSharedPtr<ISequencer> FindOpenSequencer(UObject *SequenceAsset) {
  UAssetEditorSubsystem *AssetEditors = AssetEditorsForSequences();
  IAssetEditorInstance *Editor = AssetEditors && SequenceAsset ? AssetEditors->FindEditorForAsset(SequenceAsset, false) : nullptr;
  return Editor ? static_cast<ILevelSequenceEditorToolkit *>(Editor)->GetSequencer() : TSharedPtr<ISequencer>();
}

bool OpenForCall(ULevelSequence *Sequence) {
  UAssetEditorSubsystem *AssetEditors = AssetEditorsForSequences();
  const bool bWasOpen = FindOpenSequencer(Sequence).IsValid();
  if (!AssetEditors || !AssetEditors->OpenEditorForAsset(Sequence)) {
    return false;
  }
  if (!bWasOpen) {
    OpenedByCalls.Add({Sequence, FindOpenSequencer(Sequence)});
  }
  return true;
}

void CloseOpenedByCalls() {
  for (const FOpenedByCall &Each : TArray<FOpenedByCall>(MoveTemp(OpenedByCalls))) {
    ULevelSequence *Sequence = Each.Sequencer.IsValid() ? Each.Sequence.Get() : nullptr;
    if (Sequence && AssetEditorsForSequences()->CloseAllEditorsForAsset(Sequence) > 0) {
      UE_LOG(LogEngineWireSubsystem, Log, TEXT("Closed %s, which a call had opened in Sequencer: open, it would act on the actors of the Play that starts."), *Sequence->GetPathName());
    }
  }
}
}
