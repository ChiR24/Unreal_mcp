#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// Numeric ranges as GBNF (McpGatewayGrammarRanges.cpp). A JSON number in [minimum, maximum] is a regular language over
// its text, so a grammar can hold a value to its range exactly: the integer part is split by digit count into
// fixed-width digit ranges (the classic construction behind regex range generators), and a fractional part is held
// digit by digit against the bound's own fraction where the integer part equals a bound. Bounds are read as the
// shortest decimal that round-trips their double, so 0.1 means 0.1.
namespace McpGatewayGrammar
{
namespace Detail
{
/** The GBNF body of a number (an integer when bInteger) inside Schema's bounds: minimum and maximum, and for an
 *  integer exclusiveMinimum and exclusiveMaximum too. Written without an exponent (1e3 is 1000 here); a bound of
 *  exactly 0 with none above stays the shared uint or unumber rule. Empty when Schema bounds neither side, or when
 *  minimum is above maximum (the caller then writes the plain type, and the gateway refuses every value). */
FString NumberRange(const TSharedPtr<FJsonObject>& Schema, bool bInteger);
} // namespace Detail
} // namespace McpGatewayGrammar
