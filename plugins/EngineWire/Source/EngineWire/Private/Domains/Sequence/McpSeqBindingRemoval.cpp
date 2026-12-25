#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Domains/Sequence/McpSeqEditorSupport.h"

// Removes the possessable Guid names and, first, every one under it (a component binding hangs under its actor's),
// as Sequencer's delete does: a child left behind kept its tracks under a parent that was gone. Returns how many
// children went.
// Preflight the entire forest. Explicitly naming a child of another target must not
// remove it twice, and a malformed parent cycle cannot be traversed recursively.
static bool DisjointSequenceTargets(UMovieScene& Scene, const TSet<FGuid>& Targets) {
  for (const FGuid& Target : Targets) {
    TSet<FGuid> Seen;
    FGuid Id = Target;
    while (const FMovieScenePossessable* Binding = Scene.FindPossessable(Id)) {
      if (Seen.Contains(Id)) return false;
      Seen.Add(Id);
      Id = Binding->GetParent();
      if (!Id.IsValid()) break;
      if (Targets.Contains(Id)) return false;
    }
  }
  return true;
}

static int32 RemovePossessableTree(ULevelSequence *Sequence, UMovieScene *MovieScene, const FGuid &Guid) {
  TArray<FGuid> Children;
  for (int32 Index = 0; Index < MovieScene->GetPossessableCount(); ++Index) {
    if (MovieScene->GetPossessable(Index).GetParent() == Guid) {
      Children.Add(MovieScene->GetPossessable(Index).GetGuid());
    }
  }
  int32 Removed = 0;
  for (const FGuid &Child : Children) {
    const int32 Count = RemovePossessableTree(Sequence, MovieScene, Child);
    if (Count == INDEX_NONE) return INDEX_NONE;
    Removed += 1 + Count;
  }
  if (MovieScene->FindSpawnable(Guid)) {
    if (!MovieScene->RemoveSpawnable(Guid)) return INDEX_NONE;
  } else {
    if (!MovieScene->RemovePossessable(Guid)) return INDEX_NONE;
    Sequence->UnbindPossessableObjects(Guid);
  }
  if (MovieScene->FindBinding(Guid)) return INDEX_NONE;
  return Removed;
}

bool UEngineWireSubsystem::HandleSequenceRemoveActors(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  TSharedPtr<FJsonObject> LocalPayload =
      Payload.IsValid() ? Payload : McpHandlerUtils::CreateResultObject();
  const TArray<TSharedPtr<FJsonValue>> *Arr = nullptr;
  LocalPayload->TryGetArrayField(TEXT("actorNames"), Arr);
  if (!Arr || Arr->Num() == 0) {
    SendAutomationError(Socket, RequestId,
                        TEXT("actorNames required"),
                        TEXT("INVALID_ARGUMENT"));
    return true;
  }
  UMovieScene *MovieScene = nullptr;
  ULevelSequence *LevelSeq = McpSequence::LoadOrReply(this, RequestId, Socket, LocalPayload, TEXT("sequence_remove_actors"), MovieScene);
  if (!LevelSeq) {
    return true;
  }
  TMap<FString, FGuid> Resolved;
  TSet<FGuid> Targets;
  for (const auto& V : *Arr) {
    FString Name;
    const FGuid Guid = V && V->TryGetString(Name) ? McpSequenceKeyframes::ResolveBindingGuid(MovieScene, FString(), Name) : FGuid();
    if (!Guid.IsValid() || Targets.Contains(Guid)) {
      SendAutomationError(Socket, RequestId, TEXT("Binding missing, repeated or ambiguous. Nothing was removed."), TEXT("NO_ACTORS_REMOVED"));
      return true;
    }
    Resolved.Add(Name, Guid);
    Targets.Add(Guid);
  }
  if (!DisjointSequenceTargets(*MovieScene, Targets)) {
    SendAutomationError(Socket, RequestId, TEXT("Overlapping or cyclic bindings. Name each root only. Nothing was removed."), TEXT("NO_ACTORS_REMOVED"));
    return true;
  }
  TArray<TSharedPtr<FJsonValue>> Removed;
  int32 RemovedCount = 0;
  for (const TSharedPtr<FJsonValue> &V : *Arr) {
    if (!V.IsValid() || V->Type != EJson::String)
      continue;
    FString Name = V->AsString();
    TSharedPtr<FJsonObject> Item = McpHandlerUtils::CreateResultObject();
    Item->SetStringField(TEXT("name"), Name);

    const FGuid RemovedGuid = Resolved.FindChecked(Name);
    if (RemovedGuid.IsValid()) {
      // The sequence's own object-binding map outlives RemovePossessable,
      // and without MarkPackageDirty the removal never reached disk and
      // the editor never offered to save it -- the mirror image of what
      // sequence_add_actors already does.
      LevelSeq->Modify();
      MovieScene->Modify();
      const int32 Children = RemovePossessableTree(LevelSeq, MovieScene, RemovedGuid);
      LevelSeq->MarkPackageDirty();
      if (Children == INDEX_NONE) {
        Item->SetBoolField(TEXT("success"), false);
        Item->SetStringField(TEXT("error"), TEXT("Binding removal incomplete; inspect remaining bindings."));
        Removed.Add(MakeShared<FJsonValueObject>(Item));
        continue;
      }
      Item->SetBoolField(TEXT("success"), true);
      Item->SetStringField(TEXT("status"), TEXT("Actor removed"));
      Item->SetNumberField(TEXT("childBindingsRemoved"), Children);
      RemovedCount++;
    } else {
      Item->SetBoolField(TEXT("success"), false);
      Item->SetStringField(TEXT("error"), TEXT("Actor missing or ambiguous in sequence bindings"));
    }
    Removed.Add(MakeShared<FJsonValueObject>(Item));
  }
  TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
  Out->SetArrayField(TEXT("removedActors"), Removed);
  Out->SetNumberField(TEXT("removed"), RemovedCount);
  Out->SetNumberField(TEXT("total"), Arr->Num());
  // "Actors processed for removal" read identically whether three bindings
  // went or none did; sequence_add_actors was already given real counts.
  const bool bAnyRemoved = RemovedCount == Arr->Num();
  SendAutomationResponse(Socket, RequestId, bAnyRemoved,
      FString::Printf(TEXT("%d of %d binding(s) removed from the sequence"),
                      RemovedCount, Arr->Num()),
      Out, bAnyRemoved ? FString() : RemovedCount ? TEXT("PARTIAL_FAILURE") : TEXT("NO_ACTORS_REMOVED"));
  return true;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveSequenceBindings, "EngineWire.Preservation.SequenceBindings", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveSequenceBindings::RunTest(const FString&)
{
    ULevelSequence* Sequence = NewObject<ULevelSequence>();
    Sequence->Initialize();
    UMovieScene* Scene = Sequence->GetMovieScene();
    const FGuid A = Scene->AddPossessable(TEXT("Same"), AActor::StaticClass());
    const FGuid B = Scene->AddSpawnable(TEXT("Same"), *NewObject<AActor>(Scene));
    TestFalse(TEXT("ambiguous name does not pick a binding"), McpSequenceKeyframes::ResolveBindingGuid(Scene, FString(), TEXT("Same")).IsValid());
    TestTrue(TEXT("both remain"), Scene->FindBinding(A) && Scene->FindBinding(B));
    TestEqual(TEXT("spawnable removed"), RemovePossessableTree(Sequence, Scene, B), 0);
    TestTrue(TEXT("only targeted binding removed"), !Scene->FindBinding(B) && Scene->FindBinding(A));
    TestEqual(TEXT("cannot claim the same binding twice"), RemovePossessableTree(Sequence, Scene, B), INDEX_NONE);
    const FGuid Child = Scene->AddPossessable(TEXT("Child"), AActor::StaticClass());
#if MCP_HAS_POSSESSABLE_PARENT_OWNER
    Scene->FindPossessable(Child)->SetParent(A, Scene);
#else
    Scene->FindPossessable(Child)->SetParent(A);
#endif
    TestFalse(TEXT("overlapping selection refused"), DisjointSequenceTargets(*Scene, {Child, A}));
    TestTrue(TEXT("preflight kept parent and child"), Scene->FindBinding(A) && Scene->FindBinding(Child));
    TestEqual(TEXT("removing only the root includes its child"), RemovePossessableTree(Sequence, Scene, A), 1);
    return true;
}
#endif
