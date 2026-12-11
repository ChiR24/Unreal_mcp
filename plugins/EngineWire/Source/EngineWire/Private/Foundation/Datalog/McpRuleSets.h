// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Foundation/Datalog/McpDatalog.h"

// The audits' rule sets (engine E5): each audit is a Soufflé program in Resources/Rules/<name>.dl, read by the
// incremental Datalog engine (McpDatalog.h). An audit's reader exports what it found as facts; the rules judge them;
// the audit renders the findings the rules derive. A rule set is parsed and checked once per editor session and copied
// for each run.
namespace McpRuleSets
{
/** A fresh engine holding rule set Name, with the functors every rule set may call (@lower and @upper: a symbol in
 *  lower or upper case, the case-blind comparison Unreal's names use). False with OutError when the file is missing or
 *  does not load. */
ENGINEWIRE_API bool Load(const FString& Name, McpDatalog::FEngine& Out, FString& OutError);

/** Loads Name and derives what Facts give; false with OutError when the rule set or a fact is refused. */
ENGINEWIRE_API bool Run(const FString& Name, const McpDatalog::FFactSet& Facts, McpDatalog::FEngine& Out, FString& OutError);

/** Profiling (Soufflé's -p) of every run from now on: the time to copy the loaded rule set, to load the facts and to
 *  evaluate each rule, summed by rule set. Off clears what was gathered. */
void SetProfiling(bool bOn);
/** What profiling gathered, one line per rule set and per rule that took time, slowest first. */
FString ProfileReport();

/** The rows of Relation in Out, sorted by their columns in order (numbers by value, symbols by text). */
ENGINEWIRE_API TArray<TArray<McpDatalog::FValue>> Sorted(const McpDatalog::FEngine& Engine, const FString& Relation);

/** The number in the first column of Relation's first sorted row, or Default when it has none. */
ENGINEWIRE_API int64 FirstNumber(const McpDatalog::FEngine& Engine, const FString& Relation, int64 Default = INDEX_NONE);
} // namespace McpRuleSets
