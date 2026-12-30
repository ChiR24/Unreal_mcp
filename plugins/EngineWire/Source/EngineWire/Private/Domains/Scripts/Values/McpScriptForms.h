// McpScriptForms.h: how a script's forms are read where they are written as other languages of its kind have them (McpScriptForms.cpp).
#pragma once

#include "Domains/Scripts/McpScript.h"

namespace McpScript
{
bool IsPlainName(const McpGraphCode::FSExpr& Item);
/** null, or none and nil as other languages call it. A name the script itself gave a value comes first. */
bool IsNothing(const FString& Word);
/** A statement gives no value, so before other forms it is a step on the way to one. */
bool GivesNone(const McpGraphCode::FSExpr& Form);
/** What (map ...), (filter ...) and (for ...) go over: the item's name, the list, and the forms of Body from From on, run for each item. Read
 *  from (map item list stmt ... value) and from (map (lambda (item) stmt ... value) list), either way round; Item null when it is neither. */
struct FOver
{
    const McpGraphCode::FSExpr* Item = nullptr;
    const McpGraphCode::FSExpr* List = nullptr;
    const TArray<McpGraphCode::FSExpr>* Body = nullptr;
    int32 From = 0;
};
FOver Over(const McpGraphCode::FSExpr& Form);
/** The tag of a (let name step ... value) made of a file's statements (McpScriptFiles.cpp): a block, whatever they are and use. */
inline const TCHAR* const FileBlock = TEXT("include");
/** (let name value form ...) whose forms use the name, which holds for them. Two values for one name, (let n (list 1) (list 2)), are none. */
bool IsScoped(const McpGraphCode::FSExpr& Let);
/** In (if cond step ... a step ... b) as a value: where a ends and what belongs to b begins; with an (else ...), where that stands. 0 when
 *  it cannot be told: (if c (one) (two) 0) may mean (two) for either side. A let gives no value there, so it is a step of what follows it. */
int32 FirstSideEnds(const McpGraphCode::FSExpr& If);
/** The field a script means by Name where Object has it under a neighbouring one: component_name, or path of a row with an assetPath. */
TSharedPtr<FJsonValue> FieldAlike(const FJsonObject& Object, const FString& Name);
} // namespace McpScript
