// Copyright (c) 2025 EngineWire Contributors
//
// Helpers the e-graph core's source files share (Private/Core/EGraph): number printing, the default analysis and the
// reasons a union records when no rule names it.

#pragma once

#include "CoreMinimal.h"
#include "McpEGraph.h"

namespace McpEGraphDetail
{
/** Shortest text that reads back as the same double; inf, -inf, nan and -nan for the values with no digits. */
FString NumberText(double Value);
/** Whether a token reads as a number: [+-] digits [. digits] [e [+-] digits], or a NumberText spelling of a value
 *  with no digits. The printer quotes a symbol this accepts, so the two agree on what a number is. */
bool IsNumberText(const FString& Token);
/** The value of a token IsNumberText accepts (a NaN as the quiet NaN of its sign). */
double ReadNumber(const FString& Token);
const IMcpEGraphAnalysis& DefaultAnalysis();
/** Reason of a union the caller made without one. */
const FName& Given();
/** Reason of a union that rebuilding made because two parents became equal. */
const FName& Congruence();
} // namespace McpEGraphDetail
