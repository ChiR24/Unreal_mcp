// Copyright (c) 2025 EngineWire Contributors
// Who uses a Blueprint, put right after each undo.
//
// A compile makes a class's variables anew and points the compiled code of the Blueprints that use the class at them, those on its
// list (UBlueprint::CachedDependents). Undo puts that list back with the Blueprint, as it was when the step began: one loaded since
// was off it, so the next compile left its code pointing at freed variables. A reload, which walks through all compiled code,
// closed the editor then, and so would a Play that runs it. A material put back compiles itself alone: its instances with shaders of
// their own (a landscape's) are recompiled here too.
#pragma once

namespace McpUndoneBlueprints
{
/** After each undo and redo from now on, every loaded Blueprint is on the list of each it uses, and the instances of each
 *  material that was put back have its shaders. */
void Watch();
void Unwatch();
} // namespace McpUndoneBlueprints
