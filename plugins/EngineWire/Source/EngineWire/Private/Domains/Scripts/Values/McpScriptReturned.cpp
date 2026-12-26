// Copyright (c) 2025 EngineWire Contributors
//
// What a script (McpScript.h) returned, on its reply.

#include "Domains/Scripts/McpScript.h"

namespace McpScript
{
// A picture in it, alone or in a list (the sheet of those the script took), goes to the reply's top as a screenshot's own does:
// the limit on a reply's length makes room for one there and nowhere else.
void PutReturned(const TSharedPtr<FJsonValue>& Returned, FJsonObject& Result)
{
    if (!Returned.IsValid())
    {
        return;
    }
    TArray<TSharedPtr<FJsonValue>> Values = Returned->Type == EJson::Array ? Returned->AsArray() : TArray<TSharedPtr<FJsonValue>>{Returned};
    for (TSharedPtr<FJsonValue>& Each : Values)
    {
        const TSharedPtr<FJsonObject>* Holder = nullptr;
        FString Picture;
        if (Result.HasField(TEXT("imageBase64")) || !Each.IsValid() || !Each->TryGetObject(Holder) || !(*Holder)->TryGetStringField(TEXT("imageBase64"), Picture))
        {
            continue;
        }
        const TSharedRef<FJsonObject> Rest = MakeShared<FJsonObject>();
        Rest->Values = (*Holder)->Values;
        for (const TCHAR* Field : {TEXT("imageBase64"), TEXT("mimeType")})
        {
            if (const TSharedPtr<FJsonValue> Held = Rest->TryGetField(Field)) Result.SetField(Field, Held);
            Rest->RemoveField(Field);
        }
        Each = MakeShared<FJsonValueObject>(Rest);
    }
    Result.SetField(TEXT("returned"), Returned->Type == EJson::Array ? TSharedPtr<FJsonValue>(MakeShared<FJsonValueArray>(Values)) : Values[0]);
}
} // namespace McpScript
