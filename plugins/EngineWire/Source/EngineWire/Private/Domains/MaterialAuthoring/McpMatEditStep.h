#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "ScopedTransaction.h"

// One undo step for an edit of a material or material function graph, as the material editor records one. The host,
// its editor-only data (where the graph lives from UE 5.1) and every expression in it are recorded before the handler
// changes anything, so whatever it adds, rewires, moves or removes comes back with undo. When the step closes the
// buffer drops the records of what was left alone, and the whole step when nothing changed (an edit that was refused).
// Nothing is marked dirty here: the handler does that when it has made its change.
//
// Without it a graph edit left no undo step: the next undo took back the call before it, and a failed script's
// rollback left the nodes in place. A batch opens one step and its steps nest in it, so the batch is one undo.
struct FMcpMaterialEditStep
{
    /** Host: the loaded UMaterial or UMaterialFunction, or a material instance whose overrides are about to change
     *  (recorded by itself). Payload names the action the step is titled by. */
    FMcpMaterialEditStep(UObject* Host, const TSharedPtr<FJsonObject>& Payload);

private:
    FScopedTransaction Transaction;
};
