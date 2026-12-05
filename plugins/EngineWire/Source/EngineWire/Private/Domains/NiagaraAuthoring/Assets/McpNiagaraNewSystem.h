#pragma once

#include "CoreMinimal.h"
#include "NiagaraSystem.h"

class UPackage;

/**
 * A new, empty, compiled Niagara system in Package, set up as the editor's asset factory sets one up: the system spawn
 * and update scripts get their graph and the required update module. A system made with NewObject alone holds no
 * script source, and compiling it indexes an empty array (UE 5.0 asserts). Null when the editor's Niagara module
 * cannot make one.
 */
UNiagaraSystem* McpNewNiagaraSystem(UPackage& Package, FName Name);

/**
 * Compile a Niagara system and wait for it. Left in flight, a compile crossed the next request, a save and the
 * world tick: UE 5.0 fetched the same DDC result twice and asserted (DerivedDataCache.cpp, AsyncTask). Waiting also
 * answers with the compiled system, so a module just added lists its inputs.
 */
inline void McpCompileNiagaraSystem(UNiagaraSystem& System)
{
    System.RequestCompile(false);
    System.WaitForCompilationComplete(false, false);
}
