// Copyright (c) 2025 EngineWire Contributors
// The authored burst's emitter stacks (McpJuiceBurst.cpp builds the system; McpJuiceBurstStyle.cpp the stack each
// style takes): the modules in order with their inputs linked to the look's user parameters.
#pragma once

#include "Domains/Effect/Juice/McpJuice.h"
#include "Domains/NiagaraAuthoring/McpNiagaraContext.h"

#define MCP_JUICE_AUTHORS_BURST                                                                                        \
  (MCP_HAS_NIAGARA_VERSIONED_EMITTER && MCP_HAS_NIAGARA_INPUT_OVERRIDES && MCP_HAS_NIAGARA_INITIALIZE_EMITTER_EXPORTED && \
   MCP_HAS_NIAGARA_SYSTEM_FACTORY_NEW)

#if MCP_JUICE_AUTHORS_BURST
namespace McpJuice {
struct FStackStep {
  const TCHAR *Path;
  ENiagaraScriptUsage Usage;
  TArray<TPair<const TCHAR *, const TCHAR *>> Links;    // module input, look parameter
  TArray<TPair<const TCHAR *, const TCHAR *>> Switches; // static switch, value
};
using FLookParams = TMap<FString, FNiagaraVariable>;

// An emitter of the system, empty (no template, no parent once copied in), simulated on the CPU in world space.
FNiagaraEmitterHandle *AddEmptyEmitter(UNiagaraSystem &System, const FString &Name, FString &OutWhy);
// The head emitter's stack for the look's style, and its renderer.
TArray<FStackStep> HeadStack(const FLook &Look);
bool AddHeadRenderer(FNiagaraEmitterHandle &Head, const FLook &Look, FString &OutWhy);
// Steps added to the emitter's stack, their switches set and inputs linked; UsageId picks an event handler's script.
bool ApplySteps(UNiagaraSystem &System, FNiagaraEmitterHandle &Handle, const TArray<FStackStep> &Steps, const FLookParams &Look, FString &OutWhy,
                const FGuid &UsageId = FGuid());
// Trails: a second emitter whose event handler spawns a ribbon particle at each head particle's location event, the
// head's particle ID as its ribbon ID, drawn by a ribbon renderer. Run after the system compiled once (the handler
// reads the head's event generator).
bool AddTrail(UNiagaraSystem &System, FNiagaraEmitterHandle &Head, const FEvent &Event, const FLookParams &Look, FString &OutWhy);
} // namespace McpJuice
#endif

namespace McpJuice {
// The trail emitter's name ends in this (audit_juice tells a burst's head emitters from its trail by it, on every engine).
inline const TCHAR *const TrailSuffix = TEXT("Trail");
} // namespace McpJuice
