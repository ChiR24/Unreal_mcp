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

// Commas inside nested brackets or quotes do not split, and an = inside them names nothing.
TArray<FItem> Items(const FString& Text)
{
    TArray<FItem> Out;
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
            break;
        }
        Start = At + 1;
        Equals = INDEX_NONE;
    }
    return Out;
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

EMatch CompareStructText(const FString& Sent, const FString& ReadBack, TFunctionRef<EMatch(const FString&, const FString&)> CompareScalar)
{
    const TArray<FItem> Left = Items(Sent);
    const TArray<FItem> Right = Items(ReadBack);
    // A list is the same only at the same length; a struct read back with more fields than were sent still is.
    const bool bList = Left.Num() > 0 && Left[0].Key.IsEmpty();
    EMatch Total = bList && Left.Num() != Right.Num() ? EMatch::Differs : EMatch::Same;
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
        const bool bNested = Item.Value.StartsWith(TEXT("(")) && Other->Value.StartsWith(TEXT("("));
        Total = Fold(Total, bNested ? CompareStructText(Item.Value, Other->Value, CompareScalar) : Scalars(Item.Value, Other->Value, CompareScalar));
    }
    return Total;
}
} // namespace McpExecuteVerify
