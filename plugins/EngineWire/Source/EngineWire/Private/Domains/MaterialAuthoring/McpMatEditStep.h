#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "ScopedTransaction.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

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

namespace McpMaterialAuthoringHandlers
{
// After an edit of Host (a material, or a function, which compiles nothing of its own): compiles every shader of it and runs
// Then with what does not compile, translation errors included. At once when nothing is left to compile or the reply is
// captured (a step), else from a later tick as RequestId's latent reply, the editor free for other calls meanwhile.
// In McpMatCompileMat.cpp, like the five below.
void McpWhenMaterialCompiled(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket, UObject* Host,
                             TFunction<void(UEngineWireSubsystem&, UObject&, const TArray<FString>&)> Then);
// Applies an edited material or function as the material editor's Apply does, and marks it unsaved.
void McpRecompileEdited(UObject* Host);
// A shader compiler's text with what it said in front, and of a long line of code the part it points at.
FString McpErrorFirst(const FString& Error);
// The sentence for a material with compile errors.
FString McpDoesNotCompile(const TArray<FString>& Errors);
// Why a screen effect drawn at Place (its BlendableLocation) shakes under the smoothing in use, and what helps; empty when it does not.
FString McpShakes(const UMaterial& Material, int32 Place);
// What a reply says of a compiled material: compiled, compileErrors, and a warning when it is a screen effect whose lines will
// shake. Nothing for a function, which compiles nothing of its own.
void McpTellCompiled(const UObject& Host, const TArray<FString>& Errors, const TSharedPtr<FJsonObject>& Result);
} // namespace McpMaterialAuthoringHandlers
