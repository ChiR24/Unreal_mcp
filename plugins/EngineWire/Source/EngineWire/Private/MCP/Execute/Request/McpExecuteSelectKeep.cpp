// What options.select never takes out of a reply (McpExecuteSelect.h): its undo block and a picture.

#include "MCP/Execute/Request/McpExecuteSelect.h"
#include "Dom/JsonValue.h"

namespace McpExecuteSelect
{
// The undo block (data.undo, or data.details.undo on a record that folds its fields) says whether undo reverts the call:
// put back on the trimmed copy whatever select or omit did. Out is always a fresh root; its details may be shared, so
// they are copied before the block goes in.
void KeepUndo(const TSharedPtr<FJsonObject>& Data, const TSharedPtr<FJsonObject>& Out)
{
    if (const TSharedPtr<FJsonValue>* Undo = Data->Values.Find(TEXT("undo")))
    {
        Out->SetField(TEXT("undo"), *Undo);
    }
    const TSharedPtr<FJsonObject>* Details = nullptr;
    const TSharedPtr<FJsonValue>* DetailsUndo =
        Data->TryGetObjectField(TEXT("details"), Details) && Details ? (*Details)->Values.Find(TEXT("undo")) : nullptr;
    if (DetailsUndo)
    {
        TSharedPtr<FJsonObject> Kept = MakeShared<FJsonObject>();
        const TSharedPtr<FJsonObject>* OutDetails = nullptr;
        if (Out->TryGetObjectField(TEXT("details"), OutDetails) && OutDetails)
        {
            Kept->Values = (*OutDetails)->Values;
        }
        Kept->SetField(TEXT("undo"), *DetailsUndo);
        Out->SetObjectField(TEXT("details"), Kept);
    }
}

// A picture the call returned rides in its own content block, not in the text select trims, so naming other fields
// does not drop it: a screenshot selected down to its camera fields came back with no image and no word of it.
// omit ["imageBase64"] is how a caller leaves it out.
void KeepPicture(const TSharedPtr<FJsonObject>& Data, const TSharedPtr<FJsonObject>& Out)
{
    FString Picture;
    if (!Data->TryGetStringField(TEXT("imageBase64"), Picture) || Picture.IsEmpty())
    {
        return;
    }
    for (const TCHAR* Field : {TEXT("imageBase64"), TEXT("mimeType")})
    {
        const TSharedPtr<FJsonValue>* Held = Data->Values.Find(Field);
        if (Held && !Out->HasField(Field))
        {
            Out->SetField(Field, *Held);
        }
    }
}

namespace
{
// The field names of an object, or of the first rows of a list of objects, each once in the order met.
void NamesOf(const TSharedPtr<FJsonValue>& Value, TArray<FString>& Out)
{
    if (Value.IsValid() && Value->Type == EJson::Object)
    {
        for (const auto& Pair : Value->AsObject()->Values)
        {
            Out.AddUnique(FString(*Pair.Key));
        }
    }
    else if (Value.IsValid() && Value->Type == EJson::Array)
    {
        const TArray<TSharedPtr<FJsonValue>>& Rows = Value->AsArray();
        for (int32 Index = 0; Index < Rows.Num() && Index < 8; ++Index)
        {
            if (Rows[Index].IsValid() && Rows[Index]->Type == EJson::Object) NamesOf(Rows[Index], Out);
        }
    }
}

// Segment's value in an object, or in the first row of a list that has it: select crosses a list the same way.
TSharedPtr<FJsonValue> Step(const TSharedPtr<FJsonValue>& Value, const FString& Segment)
{
    if (Value.IsValid() && Value->Type == EJson::Object)
    {
        const TSharedPtr<FJsonValue>* Field = Value->AsObject()->Values.Find(*Segment);
        return Field ? *Field : nullptr;
    }
    if (Value.IsValid() && Value->Type == EJson::Array)
    {
        for (const TSharedPtr<FJsonValue>& Row : Value->AsArray())
        {
            if (const TSharedPtr<FJsonValue> Found = Step(Row, Segment)) return Found;
        }
    }
    return nullptr;
}
} // namespace

FString FieldsAt(const TSharedPtr<FJsonObject>& Data, const FString& Path)
{
    if (!Data.IsValid())
    {
        return FString();
    }
    TArray<FString> Parts;
    Path.ParseIntoArray(Parts, TEXT("."), false);
    TSharedPtr<FJsonValue> Here = MakeShared<FJsonValueObject>(Data);
    FString Where;
    for (const FString& Part : Parts)
    {
        const TSharedPtr<FJsonValue> Next = Step(Here, Part);
        if (!Next.IsValid())
        {
            break;
        }
        Here = Next;
        Where = Where.IsEmpty() ? Part : Where + TEXT(".") + Part;
    }
    TArray<FString> Names;
    NamesOf(Here, Names);
    if (Where.IsEmpty())
    {
        Names.Remove(TEXT("success")); // the reply's own verdict and message: they ride at its top level, not in data
        Names.Remove(TEXT("message"));
    }
    if (Names.Num() == 0)
    {
        return FString(); // the path stops at a plain value or an empty list: nothing to name
    }
    const int32 More = FMath::Max(0, Names.Num() - 12);
    Names.SetNum(Names.Num() - More);
    const FString Listed = FString::Join(Names, TEXT(", ")) + (More > 0 ? FString::Printf(TEXT(" and %d more"), More) : FString());
    if (Where.IsEmpty())
    {
        return FString::Printf(TEXT(" The data holds: %s."), *Listed);
    }
    return Here->Type == EJson::Array ? FString::Printf(TEXT(" Each '%s' row holds: %s."), *Where, *Listed)
                                      : FString::Printf(TEXT(" '%s' holds: %s."), *Where, *Listed);
}

bool Declares(const TSharedPtr<FJsonObject>& Schema, const FString& Path)
{
    TArray<FString> Parts;
    Path.ParseIntoArray(Parts, TEXT("."), false);
    TSharedPtr<FJsonObject> Here = Schema;
    for (const FString& Part : Parts)
    {
        const TSharedPtr<FJsonObject>* Items = nullptr;
        while (Here.IsValid() && Here->TryGetObjectField(TEXT("items"), Items))
        {
            Here = *Items;
        }
        const TSharedPtr<FJsonObject>* Fields = nullptr;
        const TSharedPtr<FJsonObject>* Field = nullptr;
        if (!Here.IsValid() || !Here->TryGetObjectField(TEXT("properties"), Fields) || !(*Fields)->TryGetObjectField(Part, Field))
        {
            return false;
        }
        Here = *Field;
    }
    return Parts.Num() > 0;
}
} // namespace McpExecuteSelect
