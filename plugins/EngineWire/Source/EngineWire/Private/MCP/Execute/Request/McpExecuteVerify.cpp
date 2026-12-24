// McpExecuteVerify.cpp — see header.
#include "MCP/Execute/Request/McpExecuteVerify.h"

#include "Algo/AllOf.h"
#include "Dom/JsonValue.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"

namespace
{
// One spelling of an engine value: no Class'...' wrapper, no enum scope (EComponentMobility::Movable), an object path
// without its repeated name (/Game/A/SM_A.SM_A). A read-back names a value its own way, not wrongly.
// Class'/Path.Name' wrappers inside struct or array text ((Array=((Weight=1,Object="/Script/Engine.Material'/Game/M.M'")))):
// the read-back names every object reference with its class, which a caller sends without. Each becomes /Path.Name.
FString UnwrapObjectReferences(const FString& Text)
{
    FString Out;
    Out.Reserve(Text.Len());
    int32 Copied = 0;
    for (int32 At = 1; At < Text.Len() - 1; ++At)
    {
        if (Text[At] != TEXT('\'') || Text[At + 1] != TEXT('/'))
        {
            continue;
        }
        int32 Start = At;
        while (Start > Copied && (FChar::IsAlnum(Text[Start - 1]) || Text[Start - 1] == TEXT('_') || Text[Start - 1] == TEXT('/') ||
                                  Text[Start - 1] == TEXT('.') || Text[Start - 1] == TEXT(':')))
        {
            --Start;
        }
        const int32 Close = Text.Find(TEXT("'"), ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 1);
        if (Start == At || Close == INDEX_NONE)
        {
            continue;
        }
        Out += Text.Mid(Copied, Start - Copied);
        Out += Text.Mid(At + 1, Close - At - 1);
        Copied = Close + 1;
        At = Close;
    }
    return Copied == 0 ? Text : Out + Text.Mid(Copied);
}

// One engine value as Spelling reads it. bEngineName: an object path or a scoped enum value, both of which the engine
// matches whatever their case, so a read-back may give them in its own case.
struct FSpelling
{
    FString Text;
    bool bEngineName = false;
};

FSpelling Spelling(FString Text)
{
    FSpelling Out;
    Text.TrimStartAndEndInline();
    if (Text.StartsWith(TEXT("(")))
    {
        Text = UnwrapObjectReferences(Text);
    }
    int32 Quote = INDEX_NONE;
    if (Text.EndsWith(TEXT("'")) && Text.FindChar(TEXT('\''), Quote) && Quote < Text.Len() - 1)
    {
        Text = Text.Mid(Quote + 1, Text.Len() - Quote - 2);
    }
    int32 Scope = INDEX_NONE; // of "(...)" each item is spelled by itself: cut here, a struct lost all before its last enum value
    if (!Text.StartsWith(TEXT("/")) && !Text.StartsWith(TEXT("(")) && (Scope = Text.Find(TEXT("::"), ESearchCase::CaseSensitive, ESearchDir::FromEnd)) != INDEX_NONE)
    {
        Text.RightChopInline(Scope + 2);
        Out.bEngineName = true;
    }
    int32 Dot = INDEX_NONE;
    int32 Slash = INDEX_NONE;
    if (Text.StartsWith(TEXT("/")))
    {
        Out.bEngineName = true;
        if (Text.FindLastChar(TEXT('.'), Dot) && Text.FindLastChar(TEXT('/'), Slash) && Dot > Slash &&
            Text.Mid(Slash + 1, Dot - Slash - 1).Equals(Text.Mid(Dot + 1), ESearchCase::IgnoreCase))
        {
            Text.LeftInline(Dot);
        }
    }
    Out.Text = MoveTemp(Text);
    return Out;
}

// Letters, digits and underscores only: an unscoped enum value or a name, which the engine matches whatever its case,
// or plain text, which it keeps as sent.
bool IsBareIdentifier(const FString& Text)
{
    return !Text.IsEmpty() && Algo::AllOf(Text, [](TCHAR C) { return FChar::IsAlnum(C) || C == TEXT('_'); });
}

// Text matches exactly. A difference only of case matches for an object path or scoped enum value, cannot be judged
// for a bare identifier (a name or enum value matches either way, a string property does not), and differs otherwise.
McpExecuteVerify::EMatch CompareText(const FString& SentText, const FString& ReadBackText)
{
    using McpExecuteVerify::EMatch;
    if (ReadBackText == TEXT("[REDACTED]"))
    {
        return EMatch::Unknown; // a credential, masked before it got here: written or not, it cannot be told
    }
    const FSpelling Sent = Spelling(SentText);
    const FSpelling Back = Spelling(ReadBackText);
    if (Sent.Text.Equals(Back.Text, ESearchCase::CaseSensitive))
    {
        return EMatch::Same;
    }
    // Struct, list or map text: field by field over what was sent, numbers as numbers (McpExecuteVerifyText.cpp).
    if (Sent.Text.StartsWith(TEXT("(")) && Back.Text.StartsWith(TEXT("(")))
    {
        return McpExecuteVerify::CompareStructText(Sent.Text, Back.Text, CompareText);
    }
    if (!Sent.Text.Equals(Back.Text, ESearchCase::IgnoreCase))
    {
        return EMatch::Differs;
    }
    if (Sent.bEngineName || Back.bEngineName)
    {
        return EMatch::Same;
    }
    return IsBareIdentifier(Sent.Text) ? EMatch::Unknown : EMatch::Differs;
}

// A list of numbers against an object holding them under one of the engine's component orders.
McpExecuteVerify::EMatch NumbersAgainstObject(const TArray<TSharedPtr<FJsonValue>>& Numbers, const TSharedPtr<FJsonObject>& Object)
{
    using McpExecuteVerify::EMatch;
    static const TArray<TArray<FString>> Orders = {
        {TEXT("X"), TEXT("Y"), TEXT("Z"), TEXT("W")}, {TEXT("R"), TEXT("G"), TEXT("B"), TEXT("A")}, {TEXT("Pitch"), TEXT("Yaw"), TEXT("Roll")}};
    for (const TArray<FString>& Order : Orders)
    {
        if (Numbers.Num() > Order.Num() || Numbers.Num() < 2)
        {
            continue;
        }
        bool bAll = true;
        for (int32 Index = 0; Index < Numbers.Num() && bAll; ++Index)
        {
            bAll = Object->HasTypedField<EJson::Number>(Order[Index]);
        }
        if (!bAll)
        {
            continue;
        }
        EMatch Total = EMatch::Same;
        for (int32 Index = 0; Index < Numbers.Num(); ++Index)
        {
            Total = Fold(Total, McpExecuteVerify::Compare(Numbers[Index], Object->TryGetField(Order[Index])));
        }
        return Total;
    }
    return EMatch::Unknown;
}
} // namespace

namespace McpExecuteVerify
{
bool Validate(const TSharedPtr<FJsonObject>& Options, FMcpSemanticError& OutError)
{
    const TSharedPtr<FJsonValue> Value = Options.IsValid() ? Options->TryGetField(TEXT("verify")) : nullptr;
    if (Value.IsValid() && Value->Type != EJson::Boolean)
    {
        OutError = McpValidationError(TEXT("INVALID_OPTIONS"), TEXT("options.verify must be true or false."), TEXT("/options/verify"));
        return false;
    }
    return true;
}

EMatch Compare(const TSharedPtr<FJsonValue>& Sent, const TSharedPtr<FJsonValue>& ReadBack)
{
    if (!Sent.IsValid() || !ReadBack.IsValid())
    {
        return EMatch::Unknown;
    }
    if (Sent->Type == EJson::Number && ReadBack->Type == EJson::Number)
    {
        const double A = Sent->AsNumber();
        const double B = ReadBack->AsNumber();
        return FMath::Abs(A - B) <= 1e-4 * FMath::Max(1.0, FMath::Max(FMath::Abs(A), FMath::Abs(B))) ? EMatch::Same : EMatch::Differs;
    }
    if (Sent->Type == EJson::Boolean && ReadBack->Type == EJson::Boolean)
    {
        return Sent->AsBool() == ReadBack->AsBool() ? EMatch::Same : EMatch::Differs;
    }
    if (Sent->Type == EJson::String && (ReadBack->Type == EJson::String || (ReadBack->Type == EJson::Object && Sent->AsString().TrimStart().StartsWith(TEXT("(")))))
    {
        return CompareText(Sent->AsString(), ReadBack->Type == EJson::String ? ReadBack->AsString() : StructText(ReadBack));
    }
    // A vector goes in as {x, y, z} or as a list and is read back as the other.
    if ((Sent->Type == EJson::Array && ReadBack->Type == EJson::Object) || (Sent->Type == EJson::Object && ReadBack->Type == EJson::Array))
    {
        return Sent->Type == EJson::Array ? NumbersAgainstObject(Sent->AsArray(), ReadBack->AsObject()) : NumbersAgainstObject(ReadBack->AsArray(), Sent->AsObject());
    }
    if (Sent->Type == EJson::Array && ReadBack->Type == EJson::Array)
    {
        const TArray<TSharedPtr<FJsonValue>>& Left = Sent->AsArray();
        const TArray<TSharedPtr<FJsonValue>>& Right = ReadBack->AsArray();
        EMatch Total = Left.Num() == Right.Num() ? EMatch::Same : EMatch::Differs;
        for (int32 Index = 0; Total != EMatch::Differs && Index < Left.Num(); ++Index)
        {
            Total = Fold(Total, Compare(Left[Index], Right[Index]));
        }
        return Total;
    }
    if (Sent->Type == EJson::Object && ReadBack->Type == EJson::Object)
    {
        EMatch Total = EMatch::Same;
        for (const auto& Pair : Sent->AsObject()->Values)
        {
            Total = Fold(Total, Compare(Pair.Value, ReadBack->AsObject()->TryGetField(FString(*Pair.Key))));
        }
        return Total;
    }
    return EMatch::Unknown;
}

void Stamp(const TSharedPtr<FJsonObject>& Behavior, const TSharedPtr<FJsonObject>& Options,
           const TSharedPtr<FJsonObject>& Params, const TSharedPtr<FJsonObject>& Data, const TSharedPtr<FJsonObject>& Receipt)
{
    const TSharedPtr<FJsonObject>* ReadBack = nullptr;
    const TSharedPtr<FJsonObject>* CompareMap = nullptr;
    bool bVerify = true;
    if (Options.IsValid()) Options->TryGetBoolField(TEXT("verify"), bVerify);
    if (!bVerify || !Behavior.IsValid() || !Params.IsValid() || !Data.IsValid() || !Receipt.IsValid() ||
        !Behavior->TryGetObjectField(TEXT("readBack"), ReadBack) || !ReadBack || !(*ReadBack)->TryGetObjectField(TEXT("compare"), CompareMap) || !CompareMap)
    {
        return;
    }
    int32 Compared = 0;
    TArray<TSharedPtr<FJsonValue>> Mismatches;
    for (const auto& Pair : (*CompareMap)->Values)
    {
        const FString Field(*Pair.Key);
        FString Input;
        if (!Pair.Value.IsValid() || !Pair.Value->TryGetString(Input) || !Input.RemoveFromStart(TEXT("$params."), ESearchCase::CaseSensitive))
        {
            continue; // the record schema allows only "$params.<input>"
        }
        const TSharedPtr<FJsonValue> Sent = Params->TryGetField(Input);
        // A field the output contract does not declare is under details, where the reply's projection put it.
        TSharedPtr<FJsonValue> Back = Data->TryGetField(Field);
        const TSharedPtr<FJsonObject>* Details = nullptr;
        if (!Back.IsValid() && Data->TryGetObjectField(TEXT("details"), Details) && Details) Back = (*Details)->TryGetField(Field);
        const EMatch Verdict = Compare(Sent, Back);
        if (Verdict == EMatch::Unknown)
        {
            continue;
        }
        ++Compared;
        if (Verdict == EMatch::Differs)
        {
            const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("field"), Field);
            Row->SetField(TEXT("sent"), Sent);
            Row->SetField(TEXT("readBack"), Back);
            Mismatches.Add(MakeShared<FJsonValueObject>(Row));
        }
    }
    if (Compared == 0)
    {
        return;
    }
    const TSharedPtr<FJsonObject>* Existing = nullptr;
    TSharedPtr<FJsonObject> Block = Receipt->TryGetObjectField(TEXT("receipt"), Existing) && Existing ? *Existing : MakeShared<FJsonObject>();
    Block->SetBoolField(TEXT("verified"), Mismatches.Num() == 0);
    if (Mismatches.Num() > 0)
    {
        Block->SetArrayField(TEXT("mismatches"), Mismatches);
    }
    Receipt->SetObjectField(TEXT("receipt"), Block);
}
} // namespace McpExecuteVerify
