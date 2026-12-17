// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "McpAsp.h"

// The puzzle's clingo calls (McpPuzzleSolve.cpp), shared by the planner and the generator.
namespace McpPuzzle
{
int32 Number(const FString& Text);
McpAsp::FResult Run(const FString& Program, const TArray<FString>& Assume, int32 Models, double Budget, const TArray<FString>& Options = {});
/** Drops each assumption the conflict holds without, so what is left is a minimal conflict. */
TArray<FString> Shrink(const FString& Program, TArray<FString> Core, double Budget, const TArray<FString>& Options = {});
} // namespace McpPuzzle
