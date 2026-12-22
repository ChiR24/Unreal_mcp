// The undo step of a Blueprint edit whose handler opens none itself.

#pragma once

#include "Foundation/McpOwnTransaction.h"

class UBlueprint;

/**
 * Records Blueprint and each of its graphs in the open undo step, before an edit of them, without marking anything
 * dirty. A graph records its list of nodes, which nothing records when a node is added to it; the nodes themselves are
 * recorded by the engine as their pins are linked or they are removed.
 */
void McpRecordBlueprintEdit(UBlueprint* Blueprint);

/**
 * Records Blueprint's class defaults the same way, before a write to one: its default object, the components in it, and
 * Blueprint itself, which holds the default of each variable it declares as text. The default object carries no
 * transactional flag, so Modify() alone recorded nothing. Undo finds it by name: the one a compile has since made in its
 * place takes the values back.
 */
void McpRecordClassDefaults(UBlueprint* Blueprint);

/** Records Blueprint's own components the same way: its construction script with every node in it, and their templates. */
void McpRecordComponents(UBlueprint* Blueprint);

/**
 * Hands one undo step over, "Blueprint: <Edit>", for what is done to Blueprint while this lives (none for a null one).
 * Its graphs are recorded, and what Also records: the class defaults or the components, for an edit that writes those. The
 * steps that code opens for its parts nest in it, so a batch, a code write or a recipe is undone as a whole, up to each
 * compile it needs part way: FMcpOwnTransaction::FPause.
 */
struct FMcpBlueprintHandOver : FMcpOwnTransaction::FHandOver
{
    FMcpBlueprintHandOver(UBlueprint* Blueprint, const FString& Edit, void (*Also)(UBlueprint*) = nullptr);
};
