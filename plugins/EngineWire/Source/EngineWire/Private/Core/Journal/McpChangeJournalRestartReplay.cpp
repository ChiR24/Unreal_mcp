// Copyright (c) 2025 EngineWire Contributors
//
// A reply that a later call replays (the idempotency ledger keeps a keyed call's receipt and sends it again to a call with
// the same key) repeats what the call did, never the restart notice it carried (McpChangeJournalRestart.cpp): that tells
// its client once, on the reply it rode, and the open level it names is the one of that moment. A client the notice never
// reached hears it on its next reply, as the reply that carried it reports. A reply kept as a task's result (its call
// already answered with the task's id) leaves it out too: the client may never read it, so its next live reply tells it.

#include "Core/Journal/McpChangeJournal.h"

#include "Core/Journal/McpChangeJournalRestartRecord.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace McpChangeJournal
{
namespace RestartParts
{
// A reply's warnings, here and in the objects it holds, without the restart notice.
void DropNotice(const TSharedPtr<FJsonObject>& Json)
{
    for (auto& Field : Json->Values) // keyed by FString, or by a shared string in later engines
    {
        const TSharedPtr<FJsonObject>* Inner = nullptr;
        if (Field.Value.IsValid() && Field.Value->TryGetObject(Inner) && Inner && Inner->IsValid())
        {
            DropNotice(*Inner);
        }
        else if (Field.Value.IsValid() && Field.Value->Type == EJson::Array)
        {
            TArray<TSharedPtr<FJsonValue>> Items = Field.Value->AsArray();
            const bool bWarnings = FString(*Field.Key) == TEXT("warnings");
            Items.RemoveAll([bWarnings](const TSharedPtr<FJsonValue>& Item) {
                FString Text;
                return bWarnings && Item.IsValid() && Item->TryGetString(Text) && Text.StartsWith(NoticeOpening);
            });
            for (const TSharedPtr<FJsonValue>& Item : Items)
            {
                const TSharedPtr<FJsonObject>* Element = nullptr;
                if (Item.IsValid() && Item->TryGetObject(Element) && Element && Element->IsValid())
                {
                    DropNotice(*Element);
                }
            }
            Field.Value = MakeShared<FJsonValueArray>(Items);
        }
    }
}
} // namespace RestartParts

FString WithoutRestartNotice(const FString& ReplyJson)
{
    TSharedPtr<FJsonObject> Reply;
    if (!ReplyJson.Contains(RestartParts::NoticeOpening) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ReplyJson), Reply) || !Reply.IsValid())
    {
        return ReplyJson;
    }
    RestartParts::DropNotice(Reply);
    FString Kept;
    FJsonSerializer::Serialize(Reply.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Kept));
    return Kept;
}

void DropRestartNotice(const TSharedPtr<FJsonObject>& Reply)
{
    if (Reply.IsValid())
    {
        RestartParts::DropNotice(Reply);
    }
}

bool CarriesRestartNotice(const FString& ReplyJson)
{
    return ReplyJson.Contains(RestartParts::NoticeOpening);
}
} // namespace McpChangeJournal
