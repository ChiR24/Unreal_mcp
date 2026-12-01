// Copyright (c) 2025 EngineWire Contributors
//
// Text in and out of ASP string constants (McpAsp.h).

#include "McpAsp.h"

namespace McpAsp
{
FString Quote(const FString& Text)
{
    FString Out(TEXT("\""));
    for (const TCHAR Char : Text)
    {
        Out += Char == TEXT('\\') ? FString(TEXT("\\\\")) : Char == TEXT('"') ? FString(TEXT("\\\"")) : Char == TEXT('\n') ? FString(TEXT("\\n"))
                                                                                                       : FString(1, &Char);
    }
    return Out + TEXT("\"");
}

FString Unquote(const FString& Argument)
{
    if (Argument.Len() < 2 || !Argument.StartsWith(TEXT("\"")) || !Argument.EndsWith(TEXT("\"")))
    {
        return Argument;
    }
    FString Out;
    for (int32 At = 1; At < Argument.Len() - 1; ++At)
    {
        const TCHAR Char = Argument[At];
        if (Char == TEXT('\\') && At + 1 < Argument.Len() - 1)
        {
            const TCHAR Next = Argument[++At];
            Out += Next == TEXT('n') ? TEXT('\n') : Next;
            continue;
        }
        Out += Char;
    }
    return Out;
}
} // namespace McpAsp
