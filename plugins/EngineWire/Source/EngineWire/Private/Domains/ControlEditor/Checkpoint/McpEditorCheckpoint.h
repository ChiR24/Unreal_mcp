// McpEditorCheckpoint.h — control_editor restore_point: a point to roll the editor back to that undoes only what calls
// through this server changed. Which steps are this server's comes from the undo ledger (McpUndoLedger), so a rollback
// refuses before undoing anything when a step in the way was the user's, or when the history was cleared since. Each
// caller has a point of its own; a caller held to paths sees and undoes only its own steps (StepAccess).
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class UEngineWireSubsystem;
class FMcpBridgeWebSocket;
class FTransaction;
class UBlueprint;
class UPackage;

namespace McpEditorCheckpoint
{
// Internal to a script rollback, not the filtered, bounded list on a checkpoint reply. Never save a replacement
// object under the same name, a newly made package, or anything another request touched after our save.
struct FRunFiles
{
    TMap<FName, TWeakObjectPtr<UPackage>> Saved;
    TSet<FName> Unsafe;
    TSet<TWeakObjectPtr<UPackage>> Undone;
    TSet<FName> Created;
};

// op begin | status | rollback | end, on the caller's own restore point (one per caller); label names it on begin. Run
// names the request a script's own restore point belongs to (run_script passes its request id): its rollback undoes only
// that request's steps, so a step another call made while the script waited on a step that answers later is in the way
// as a user's is, and no other call of that caller may begin, roll back or end it while the script runs.
bool Handle(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Run = FString(), FRunFiles* Files = nullptr);

// Whether the caller being served may apply Step (undo, redo or roll it back). The editor keeps one undo history for
// every caller: a caller held to paths applies only a step its own calls made (NotCallers otherwise, and is told nothing
// of it) and only when the step changes nothing outside its paths (Outside; an actor or its component counts as its
// level's, and the transient package, where the selection lives, is no one's). How many objects lie outside is not
// counted: the caller's own step can change another team's objects as a side effect (a component that reads its mesh),
// and their number is that team's. Any other caller may apply any step.
enum class EStepAccess : uint8
{
    Allowed,
    NotCallers,
    Outside,
};
EStepAccess StepAccess(const FTransaction* Step);

// The Blueprints Steps change, read before they are applied: applying one can clear the history it lives in, and what it
// changed may be collected. The engine compiles none of them on undo.
TArray<TWeakObjectPtr<UBlueprint>> StepBlueprints(const TArray<const FTransaction*>& Steps, FRunFiles* Files = nullptr);

// Closes an open restore point and unbinds its engine delegates: a module unload (Live Coding) must leave none behind.
void Shutdown();
}
