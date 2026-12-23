#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonValue.h"

class UBlueprint;

namespace McpBlueprintHandlers {
// Writes a defaultValue into a variable that the last compile already put on the
// generated class. A scalar is the variable's export text, checked by importing it
// into the class default object the way the compiler does (the compiler only warns
// on text it cannot parse and keeps the zero value). An object or array (a vector
// {x,y,z}, a color, a list) goes through the converter set_default uses, and its
// export text becomes the variable's DefaultValue so later compiles keep it.
// An object or array the class default already holds (a new variable's, which
// the compile that added it gave every copy) changes nothing and compiles nothing.
// False, with OutError, when the property cannot take the value, or (OutCode PATH_NOT_PERMITTED, the class default
// left as it was) when the new default would change a copy outside a held caller's paths.
// The class default object holds the value at once; nothing is compiled, so a caller writing many compiles once after.
// bOutWaits is set true when an object or array default's text waits for that compile.
bool McpWriteVariableDefault(UBlueprint *Blueprint, FName VarName,
                             const TSharedPtr<FJsonValue> &Value,
                             FString &OutError, const TCHAR **OutCode = nullptr, bool *bOutWaits = nullptr);

// McpWriteVariableDefault, then the compile that carries an object or array default onto the class.
bool McpApplyVariableDefault(UBlueprint *Blueprint, FName VarName,
                             const TSharedPtr<FJsonValue> &Value,
                             FString &OutError, const TCHAR **OutCode = nullptr);

// The DefaultValue text for an object or array default of a variable just added, read off the skeleton class the
// Blueprint regenerated as the variable went in, before the compile that puts it on the generated class. Given as the
// variable's DefaultValue, that compile builds the class default, every placed copy and every Blueprint made from this
// one with it, as it does a scalar default, so nothing is written to a copy after the compile. Empty when Value is a
// scalar (its own text is the DefaultValue), the skeleton has no such variable, or the variable cannot take the value
// (McpApplyVariableDefault says why after the compile).
FString McpNewVariableDefaultText(UBlueprint *Blueprint, FName VarName, const TSharedPtr<FJsonValue> &Value);

// Why a variable just added and compiled is not what was asked for: renamed by the compiler, since its name is another
// member's, or without its default. Empty, with the default on the class, when it is; OutCode is the refusal's.
FString McpNewVariableFault(UBlueprint *Blueprint, const FString &VarName, const TSharedPtr<FJsonValue> &Default, const TCHAR *&OutCode);
} // namespace McpBlueprintHandlers
