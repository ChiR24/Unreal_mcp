#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class AActor;

// What a request spawned, moved or redrew in the editor level is checked on the fly, whatever capability did it: the
// reply's warnings name an actor left sunk, floating, intersecting or z-fighting, a mesh slot on the engine's default
// grid, a text still reading "Text" and a copy pasted onto its original. A caller that never runs audit_placement still
// hears what audit_placement would have told it about the actors it touched.
namespace McpChangeWatch
{
/** Starts noting the editor-level actors this request spawns or modifies (game thread, before its handler runs). */
void Begin(const FString& RequestId);
/** Stops noting: the handler returned. A reply sent after it (a latent task) carries no checks. */
void End();
/** The open brackets close with no reply yet (a script that waits): the request's next ones go on from their notes. */
void Keep(const FString& RequestId);
/** The same for a script's step in brackets of its own (an import): judged once, with the script's reply. The parts of one
 *  actor imported in turn had it measured whole after each, half a minute a time. False when StepId is no script's step. */
bool KeepForScript(const FString& StepId);
/** The request was answered without its checks (it failed): what was kept for it goes. */
void Forget(const FString& RequestId);
/** Appends the checks' findings to Result's warnings when Result answers the watched request. */
void AddWarnings(const FString& RequestId, const TSharedPtr<FJsonObject>& Result);
/** This actor's reply already reports its placement (spawn, set_transform): only what it shows is checked. */
void NotePlacementReported(const AActor* Actor);
/** What several actors have in common ("'Shop3': no mesh", "'Shop6': no mesh") as one line, "'Shop3', 'Shop6': no mesh": five shops of one
 *  Blueprint took half the list. */
void TellTogether(TArray<FString>& Lines);
} // namespace McpChangeWatch
