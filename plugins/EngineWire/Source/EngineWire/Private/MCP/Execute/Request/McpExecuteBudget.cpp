// McpExecuteBudget.cpp — see header.
#include "MCP/Execute/Request/McpExecuteBudget.h"

#include "Dom/JsonValue.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Execute/McpNativeReceiptRedaction.h"
#include "MCP/Protocol/McpJsonRpcReplyFields.h"

namespace
{
// A rebuilt copy of Value with every string longer than Limit cut; Path names where it sits, for OutCut. A picture
// (imageBase64) is never cut: it rides whole in its own content block, and a cut one would not decode.
TSharedPtr<FJsonValue> Cut(const TSharedPtr<FJsonValue>& Value, int32 Limit, const FString& Path, TArray<FString>& OutCut)
{
    if (!Value.IsValid())
    {
        return Value;
    }
    if (Value->Type == EJson::String)
    {
        const FString Text = Value->AsString();
        if (Text.Len() <= Limit)
        {
            return Value;
        }
        OutCut.Add(FString::Printf(TEXT("%s (%d characters)"), *Path, Text.Len()));
        return MakeShared<FJsonValueString>(FString::Printf(TEXT("%s... [%d more characters cut]"), *Text.Left(Limit), Text.Len() - Limit));
    }
    if (Value->Type == EJson::Array)
    {
        TArray<TSharedPtr<FJsonValue>> Items;
        for (const TSharedPtr<FJsonValue>& Item : Value->AsArray())
        {
            Items.Add(Cut(Item, Limit, FString::Printf(TEXT("%s[%d]"), *Path, Items.Num()), OutCut));
        }
        return MakeShared<FJsonValueArray>(Items);
    }
    if (Value->Type == EJson::Object)
    {
        const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
        for (const auto& Pair : Value->AsObject()->Values)
        {
            const FString Key(*Pair.Key); // FString on every engine: 5.8 keys the map by another string type
            Out->SetField(Key, Key == TEXT("imageBase64") ? Pair.Value
                                   : Cut(Pair.Value, Limit, Path.IsEmpty() ? Key : Path + TEXT(".") + Key, OutCut));
        }
        return MakeShared<FJsonValueObject>(Out);
    }
    return Value;
}

// The first names of an output schema's fields of one kind: values (text, numbers, switches) or lists. A suggestion
// names real fields with them: a made-up name in an example is sent as it stands.
TArray<FString> OutputFields(const TSharedPtr<FJsonObject>& OutputSchema, bool bLists, int32 Max)
{
    TArray<FString> Names;
    const TSharedPtr<FJsonObject>* Properties = nullptr;
    if (!OutputSchema.IsValid() || !OutputSchema->TryGetObjectField(TEXT("properties"), Properties) || Properties == nullptr)
    {
        return Names;
    }
    for (const auto& Pair : (*Properties)->Values)
    {
        const FString Key(*Pair.Key);
        const TSharedPtr<FJsonObject>* Property = nullptr;
        FString Type;
        const bool bTyped = Pair.Value.IsValid() && Pair.Value->TryGetObject(Property) && Property && (*Property)->TryGetStringField(TEXT("type"), Type);
        const bool bKind = bLists ? Type == TEXT("array") : (Type == TEXT("string") || Type == TEXT("number") || Type == TEXT("integer") || Type == TEXT("boolean"));
        if (bTyped && bKind && Names.Num() < Max && Key != TEXT("success") && Key != TEXT("message"))
        {
            Names.Add(Key);
        }
    }
    return Names;
}
} // namespace

namespace McpExecuteBudget
{
bool Validate(const TSharedPtr<FJsonObject>& Options, FMcpSemanticError& OutError)
{
    const TSharedPtr<FJsonValue> Value = Options.IsValid() ? Options->TryGetField(TEXT("maxReplyChars")) : nullptr;
    if (!Value.IsValid())
    {
        return true;
    }
    double Number = 0.0;
    if (Value->Type != EJson::Number || !Value->TryGetNumber(Number) || Number != FMath::FloorToDouble(Number) ||
        Number < 1.0)
    {
        OutError = McpValidationError(TEXT("INVALID_OPTIONS"), FString::Printf(
            TEXT("options.maxReplyChars must be a whole number of characters, %d to %d (a smaller or larger one is read as the nearest)."), MinChars, MaxChars),
            TEXT("/options/maxReplyChars"));
        return false;
    }
    return true;
}

int32 Of(const TSharedPtr<FJsonObject>& Options)
{
    double Number = 0.0;
    return Options.IsValid() && Options->TryGetNumberField(TEXT("maxReplyChars"), Number)
        ? static_cast<int32>(FMath::Clamp(Number, static_cast<double>(MinChars), static_cast<double>(MaxChars))) : 0;
}

TSharedPtr<FJsonObject> DropExtras(const TSharedPtr<FJsonObject>& Payload, const TSharedPtr<FJsonObject>& OutputSchema,
                                   int32 Budget, TArray<FString>& OutCuts)
{
    if (!Payload.IsValid() || !McpSerializedResultExceeds(Payload, Budget))
    {
        return Payload;
    }
    TArray<FString> Required;
    if (OutputSchema.IsValid())
    {
        OutputSchema->TryGetStringArrayField(TEXT("required"), Required);
    }
    TSharedPtr<FJsonObject> Out = McpJsonRpcReplyFields::Copy(Payload);
    for (const TCHAR* Field : {TEXT("details"), TEXT("examples")})
    {
        if (Out->HasField(Field) && !Required.Contains(Field))
        {
            Out->RemoveField(Field);
            OutCuts.Add(FString::Printf(TEXT("dropped %s"), Field));
        }
    }
    return Out;
}

bool CutStrings(TSharedPtr<FJsonObject>& Payload, int32 Budget, TArray<FString>& OutCuts, const TFunction<bool()>& Page)
{
    if (!Payload.IsValid() || !McpSerializedResultExceeds(Payload, Budget))
    {
        return Payload.IsValid();
    }
    // Each limit cuts the original, so a cut string's count is what it lost; the first limit that fits wins, its lists paged
    // where that makes it fit: a graph's code was cut to 200 characters for the sake of a list of its nodes left whole.
    const TSharedPtr<FJsonValue> Original = MakeShared<FJsonValueObject>(Payload);
    TArray<FString> CutPaths;
    int32 Used = 0;
    bool bFits = false;
    for (const int32 Limit : {8000, 4000, 1000, 200})
    {
        CutPaths.Reset();
        Payload = Cut(Original, Limit, FString(), CutPaths)->AsObject();
        Used = Limit;
        bFits = !McpSerializedResultExceeds(Payload, Budget) || (Page && Page());
        if (bFits)
        {
            break;
        }
    }
    if (CutPaths.Num() > 0)
    {
        const TArray<FString> Shown(CutPaths.GetData(), FMath::Min(5, CutPaths.Num()));
        OutCuts.Add(FString::Printf(TEXT("cut %d string(s) to %d characters: %s%s"), CutPaths.Num(), Used,
                                    *FString::Join(Shown, TEXT(", ")), CutPaths.Num() > 5 ? TEXT(", ...") : TEXT("")));
    }
    return bFits;
}

bool DropLargest(TSharedPtr<FJsonObject>& Payload, const TSharedPtr<FJsonObject>& OutputSchema, int32 Limit, TArray<FString>& OutCuts, bool bRead)
{
    if (!Payload.IsValid())
    {
        return false;
    }
    TArray<FString> Kept = {TEXT("success"), TEXT("message"), TEXT("error"), TEXT("errorCode"), TEXT("imageBase64")};
    const TArray<FString> Verdict = Kept;
    TArray<FString> Required;
    if (OutputSchema.IsValid() && OutputSchema->TryGetStringArrayField(TEXT("required"), Required))
    {
        Kept.Append(Required);
    }
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->Values = Payload->Values;
    while (McpSerializedResultExceeds(Out, Limit))
    {
        FString Largest;
        int64 LargestChars = 0;
        for (const auto& Pair : Out->Values)
        {
            const FString Key(*Pair.Key); // FString on every engine: 5.8 keys the map by another string type
            const TSharedPtr<FJsonObject> Alone = MakeShared<FJsonObject>();
            Alone->SetField(Key, Pair.Value);
            int64 Chars = 0;
            McpSerializedResultExceeds(Alone, 0, &Chars);
            if (!Kept.Contains(Key) && Chars > LargestChars)
            {
                Largest = Key;
                LargestChars = Chars;
            }
        }
        if (Largest.IsEmpty())
        {
            // What must stay is too large by itself: a call that changed something answers all the same, its long strings cut.
            // A graph write, whose contract requires the code, read as failed at a small ceiling, and its edit was sent again.
            TSharedPtr<FJsonObject> Rest = Out;
            const bool bCut = !bRead && CutStrings(Rest, Limit, OutCuts);
            Payload = bCut ? Rest : Payload;
            return bCut;
        }
        Out->RemoveField(Largest);
        OutCuts.Add(FString::Printf(TEXT("left out %s (%lld characters): "), *Largest, LargestChars) +
                    (bRead ? FString::Printf(TEXT("options.select [\"%s\"] reads it alone, or raise maxReplyChars"), *Largest)
                           : FString(TEXT("the call ran, so do not send it again for it"))));
    }
    // A read that kept its verdict alone has answered nothing (a picture is an answer): refused, it says how to come under
    // the limit.
    bool bAnswers = !bRead || Out->HasField(TEXT("imageBase64"));
    for (const auto& Pair : Out->Values)
    {
        bAnswers |= !Verdict.Contains(FString(*Pair.Key));
    }
    Payload = bAnswers ? Out : Payload;
    return bAnswers;
}

TArray<FString> FitSuggestions(const TSharedPtr<FJsonObject>& OutputSchema)
{
    const TArray<FString> Fields = OutputFields(OutputSchema, false, 3);
    const TArray<FString> Lists = OutputFields(OutputSchema, true, 1);
    TArray<FString> Ways;
    Ways.Add(Fields.Num() > 0
        ? FString::Printf(TEXT("keep only the fields you read, such as options.select [\"%s\"]"), *FString::Join(Fields, TEXT("\", \"")))
        : FString(TEXT("keep only the fields you read with options.select (describe lists their names under outputSchema)")));
    if (Lists.Num() > 0)
    {
        Ways.Add(FString::Printf(TEXT("count a list instead of reading it, such as options.aggregate {\"field\": \"%s\"}"), *Lists[0]));
    }
    return Ways;
}
} // namespace McpExecuteBudget
