// McpExecuteVerifyText.cpp — CompareStructText (see McpExecuteVerify.h). A caller sends "(R=0.2,G=0.03,B=0.02,A=0.6)"
// or only the fields it changes, and the read-back prints every field at six decimals:
// "(R=0.200000,G=0.030000,B=0.020000,A=0.600000)". The same value, in another spelling.

#include "MCP/Execute/Request/McpExecuteVerify.h"

namespace McpExecuteVerify
{
namespace
{
// One item of "(...)" at its top level: Key=Value, or a bare Value in a list (Key empty).
struct FItem
{
    FString Key;
    FString Value;
};

// Commas inside nested brackets or quotes do not split, and an = inside them names nothing. False when Text is not one
// "(...)" from end to end but plain text that opens with a bracket: "(E) Open".
bool Items(const FString& Text, TArray<FItem>& Out)
{
    int32 Depth = 0;
    int32 Start = 1;
    int32 Equals = INDEX_NONE;
    bool bQuoted = false;
    for (int32 At = 1; At < Text.Len(); ++At)
    {
        const TCHAR C = Text[At];
        if (C == TEXT('"') && Text[At - 1] != TEXT('\\'))
        {
            bQuoted = !bQuoted;
        }
        if (bQuoted)
        {
            continue;
        }
        Depth += C == TEXT('(') ? 1 : C == TEXT(')') ? -1 : 0;
        if (C == TEXT('=') && Depth == 0 && Equals == INDEX_NONE)
        {
            Equals = At;
        }
        if ((C != TEXT(',') || Depth != 0) && Depth >= 0)
        {
            continue;
        }
        if (At > Start)
        {
            const int32 From = Equals == INDEX_NONE ? Start : Equals + 1;
            FItem& Item = Out.AddDefaulted_GetRef();
            Item.Key = Equals == INDEX_NONE ? FString() : Text.Mid(Start, Equals - Start).TrimStartAndEnd();
            Item.Value = Text.Mid(From, At - From).TrimStartAndEnd();
        }
        if (Depth < 0)
        {
            return At == Text.Len() - 1;
        }
        Start = At + 1;
        Equals = INDEX_NONE;
    }
    return false;
}

bool IsBool(const FString& Text)
{
    return Text.Equals(TEXT("true"), ESearchCase::IgnoreCase) || Text.Equals(TEXT("false"), ESearchCase::IgnoreCase);
}

EMatch Scalars(const FString& Sent, const FString& ReadBack, TFunctionRef<EMatch(const FString&, const FString&)> CompareScalar)
{
    // The engine quotes a string inside struct text; a caller may send it bare.
    const FString A = Sent.TrimQuotes();
    const FString B = ReadBack.TrimQuotes();
    if (A.IsNumeric() && B.IsNumeric())
    {
        const double X = FCString::Atod(*A);
        const double Y = FCString::Atod(*B);
        return FMath::Abs(X - Y) <= 1e-4 * FMath::Max(1.0, FMath::Max(FMath::Abs(X), FMath::Abs(Y))) ? EMatch::Same : EMatch::Differs;
    }
    if (IsBool(A) && IsBool(B))
    {
        return A.ToBool() == B.ToBool() ? EMatch::Same : EMatch::Differs;
    }
    return CompareScalar(A, B);
}
} // namespace

FString StructText(const TSharedPtr<FJsonValue>& Value)
{
    TArray<FString> Parts;
    switch (Value.IsValid() ? Value->Type : EJson::Null)
    {
    case EJson::Object:
        for (const auto& Field : Value->AsObject()->Values)
        {
            Parts.Add(FString(*Field.Key) + TEXT("=") + StructText(Field.Value));
        }
        return TEXT("(") + FString::Join(Parts, TEXT(",")) + TEXT(")");
    case EJson::Array:
        for (const TSharedPtr<FJsonValue>& Each : Value->AsArray())
        {
            Parts.Add(StructText(Each));
        }
        return Parts.Num() > 0 ? TEXT("(") + FString::Join(Parts, TEXT(",")) + TEXT(")") : FString();
    case EJson::String: return TEXT("\"") + Value->AsString().Replace(TEXT("\""), TEXT("\\\"")) + TEXT("\"");
    case EJson::Number: return FString::Printf(TEXT("%.17g"), Value->AsNumber());
    case EJson::Boolean: return Value->AsBool() ? TEXT("True") : TEXT("False");
    default: return TEXT("None");
    }
}

EMatch CompareStructText(const FString& Sent, const FString& ReadBack, TFunctionRef<EMatch(const FString&, const FString&)> CompareScalar)
{
    TArray<FItem> Left;
    TArray<FItem> Right;
    const bool bSentOne = Items(Sent, Left);
    if (!Items(ReadBack, Right) || !bSentOne)
    {
        return EMatch::Differs; // plain text, and not the same: the caller compared the two whole first
    }
    // A list is the same only at the same length, none included; a struct read back with more fields than were sent still
    // is. "()" for a struct sends no field, so there is nothing to judge.
    const TArray<FItem>& Shown = Left.Num() > 0 ? Left : Right;
    // A place inside a struct is read back as a list: (X=1,Y=2,Z=3) against (1,2,3), in the engine's order.
    const bool bList = Shown.Num() > 0 && (Shown[0].Key.IsEmpty() || (Right.Num() == 3 && Left.Num() == 3 && Right[0].Key.IsEmpty()));
    EMatch Total = bList && Left.Num() != Right.Num() ? EMatch::Differs : Left.Num() == 0 && Right.Num() > 0 ? EMatch::Unknown : EMatch::Same;
    for (int32 Index = 0; Index < Left.Num() && Total != EMatch::Differs; ++Index)
    {
        const FItem& Item = Left[Index];
        const FItem* Other = bList ? &Right[Index]
                                   : Right.FindByPredicate([&Item](const FItem& Read) { return Read.Key.Equals(Item.Key, ESearchCase::IgnoreCase); });
        if (!Other)
        {
            Total = Fold(Total, EMatch::Unknown); // a field the read-back does not print: no verdict
            continue;
        }
        if (Item.Value == TEXT("()") && Other->Value.IsEmpty())
        {
            continue; // an empty list prints as nothing
        }
        const bool bNested = Item.Value.StartsWith(TEXT("(")) && Other->Value.StartsWith(TEXT("("));
        Total = Fold(Total, bNested ? CompareStructText(Item.Value, Other->Value, CompareScalar) : Scalars(Item.Value, Other->Value, CompareScalar));
    }
    return Total;
}
} // namespace McpExecuteVerify
