#include "Foundation/HandlerUtils/McpTextEdits.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpTextEdits
{
namespace
{
int32 TimesIn(const FString& Text, const FString& Find)
{
    int32 Times = 0;
    for (int32 At = Text.Find(Find, ESearchCase::CaseSensitive); At != INDEX_NONE;
         At = Text.Find(Find, ESearchCase::CaseSensitive, ESearchDir::FromStart, At + Find.Len()))
    {
        ++Times;
    }
    return Times;
}

// Where Find's first line stands, with what really follows it there: what a find that is nearly right has to be.
FString Near(const TArray<FPiece>& Pieces, const FString& Find)
{
    TArray<FString> Wanted;
    Find.TrimStartAndEnd().ParseIntoArrayLines(Wanted, false);
    for (const FPiece& Piece : Pieces)
    {
        TArray<FString> Lines;
        Piece.Text.ParseIntoArrayLines(Lines, false);
        const int32 At = Wanted.Num() == 0 ? INDEX_NONE : Lines.IndexOfByPredicate([&Wanted](const FString& Line) { return Line.Contains(Wanted[0].TrimEnd(), ESearchCase::CaseSensitive); });
        if (At != INDEX_NONE)
        {
            TArray<FString> There(&Lines[At], FMath::Min3(Wanted.Num(), Lines.Num() - At, 12));
            for (FString& Line : There)
            {
                Line.LeftInline(400); // one line of HLSL can be all of it
            }
            return FString::Printf(TEXT(" Its first line stands in %s, where the code reads:\n%s"), *Piece.Name, *FString::Join(There, TEXT("\n")));
        }
    }
    return FString();
}
} // namespace

bool Read(const TSharedPtr<FJsonObject>& Payload, TArray<TPair<FString, FString>>& OutEdits, FString& OutError, FString& OutErrorCode)
{
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (!Payload.IsValid() || !Payload->TryGetArrayField(TEXT("edits"), Rows) || !Rows || Rows->Num() == 0)
    {
        return true;
    }
    FString Code;
    if (Payload->TryGetStringField(TEXT("code"), Code) && !Code.IsEmpty())
    {
        OutErrorCode = TEXT("INVALID_ARGUMENT");
        OutError = TEXT("code sends the whole text, edits changes places in the one there is: send one of them. Nothing was written.");
        return false;
    }
    if (!McpCapabilityPrincipal::ActiveRequestHoldsScope(EMcpCapabilityScope::Read))
    {
        OutErrorCode = TEXT("SCOPE_NOT_GRANTED");
        OutError = TEXT("edits reads the text there is, which needs the read scope too; this caller does not hold it. Nothing was written: send the whole text as code.");
        return false;
    }
    for (const TSharedPtr<FJsonValue>& Row : *Rows)
    {
        const TSharedPtr<FJsonObject>* Edit = nullptr;
        TPair<FString, FString>& Each = OutEdits.AddDefaulted_GetRef();
        if (Row.IsValid() && Row->TryGetObject(Edit) && Edit)
        {
            (*Edit)->TryGetStringField(TEXT("find"), Each.Key);
            (*Edit)->TryGetStringField(TEXT("replaceWith"), Each.Value);
        }
    }
    return true;
}

bool Apply(TArray<FPiece>& Pieces, const TArray<TPair<FString, FString>>& Edits, const TCHAR* Nowhere, FString& OutError, FString& OutErrorCode,
           TFunctionRef<void(int32, TPair<FString, FString>&)> Reread)
{
    for (int32 At = 0; At < Edits.Num(); ++At)
    {
        TPair<FString, FString> Edit(Edits[At].Key.Replace(TEXT("\r\n"), TEXT("\n")), Edits[At].Value.Replace(TEXT("\r\n"), TEXT("\n")));
        const FString& Find = Edit.Key;
        if (!Find.IsEmpty() && !Pieces.ContainsByPredicate([&Find](const FPiece& Piece) { return Piece.Text.Contains(Find, ESearchCase::CaseSensitive); }))
        {
            Reread(At, Edit);
        }
        int32 Times = 0;
        FPiece* Holder = nullptr;
        TArray<FString> Where;
        for (FPiece& Piece : Pieces)
        {
            if (const int32 Here = Find.IsEmpty() ? 0 : TimesIn(Piece.Text, Find))
            {
                Times += Here;
                Holder = &Piece;
                Where.Add(Piece.Name);
            }
        }
        if (Times != 1)
        {
            OutErrorCode = Times == 0 ? TEXT("EDIT_NOT_FOUND") : TEXT("EDIT_AMBIGUOUS");
            OutError = Times == 0
                ? FString::Printf(TEXT("edits[%d].find stands %s. Nothing was written.%s"), At, Nowhere, *Near(Pieces, Find))
                : FString::Printf(TEXT("edits[%d].find stands %d times (in %s): take in more of the lines around it. Nothing was written."), At, Times, *FString::Join(Where, TEXT(", ")));
            return false;
        }
        Holder->Text.ReplaceInline(*Find, *Edit.Value, ESearchCase::CaseSensitive);
        Holder->bChanged = true;
    }
    return true;
}
} // namespace McpTextEdits
