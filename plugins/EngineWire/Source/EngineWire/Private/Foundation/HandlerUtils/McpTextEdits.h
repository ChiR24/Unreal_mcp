// McpTextEdits.h — edits: [{find, replaceWith}], a few places of a long text changed without sending the rest again: the code of a
// Blueprint (McpGraphCodeEdits.cpp), the HLSL of a material's Custom node (McpMatUpdateCustomExpr.cpp).

#pragma once

#include "CoreMinimal.h"

class FJsonObject;

namespace McpTextEdits
{
/** A part of the text that is written whole when a place in it changes: one function of many, or all there is. */
struct FPiece
{
    FString Name;
    FString Text;
    bool bChanged = false;
};

/** The edits a call sends, none when it sends none. False when it sends the whole text as code too, or its caller may not read
 *  what is there: an edit that does not fit is answered with it, and write does not imply read. */
bool Read(const TSharedPtr<FJsonObject>& Payload, TArray<TPair<FString, FString>>& OutEdits, FString& OutError, FString& OutErrorCode);

/** Replaces each find, one after the other: it must stand exactly once in all of Pieces together. False with EDIT_NOT_FOUND or
 *  EDIT_AMBIGUOUS and why, nothing of Pieces then to be written; Nowhere ends "edits[0].find stands ...": where it was looked
 *  for, and how the text is given. Reread is handed the place in Edits and the pair of a find that stands nowhere, to word it
 *  as the text has it. */
bool Apply(TArray<FPiece>& Pieces, const TArray<TPair<FString, FString>>& Edits, const TCHAR* Nowhere, FString& OutError, FString& OutErrorCode,
           TFunctionRef<void(int32, TPair<FString, FString>&)> Reread = [](int32, TPair<FString, FString>&) {});
} // namespace McpTextEdits
