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
} // namespace McpExecuteSelect
