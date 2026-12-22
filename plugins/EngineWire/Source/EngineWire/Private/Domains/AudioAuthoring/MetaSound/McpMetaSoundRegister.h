#pragma once

#include "CoreMinimal.h"

namespace McpAudioAuthoring
{
/**
 * Registers the graph a MetaSound's document holds now, as the MetaSound editor does after each of its edits; nothing for
 * any other asset. A MetaSound plays the graph the frontend registered at its first play, and later plays reuse it: an
 * edit was saved while the editor kept playing the old graph until a restart (nine gain changes measured as before).
 */
void RegisterMetaSoundGraph(UObject* Asset);

/**
 * While on, an undo or a redo that changes a MetaSound registers its graph too, whoever made it. The engine does so only
 * for one whose own editor has made it an editor graph: any other had its document put back and went on playing the
 * edited graph (a gain undone from 0.01 to 0.5 still measured -47 dB).
 */
void WatchMetaSoundUndo(bool bWatch);
}
