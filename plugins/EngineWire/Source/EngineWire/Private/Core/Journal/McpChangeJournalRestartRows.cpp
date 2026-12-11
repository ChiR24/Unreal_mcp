// Copyright (c) 2025 EngineWire Contributors
//
// A client's row in a restart record (McpChangeJournalRestartRecord.cpp reads the records, McpChangeJournalRestart.cpp
// writes this run's): its latest call, when that run started, the packages it left unsaved (at most MaxPlacesKept, with
// how many there were) and, for this run's own rows, the file each one's change is in.

#include "Core/Journal/McpChangeJournalRestartRecord.h"

#include "Dom/JsonValue.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

namespace McpChangeJournal
{
namespace RestartParts
{
FClientWork ReadWork(const TSharedPtr<FJsonObject>& Row)
{
    FClientWork Work;
    Row->TryGetStringField(TEXT("lastCallUtc"), Work.LastCallUtc);
    Row->TryGetStringField(TEXT("runStartUtc"), Work.RunStartUtc);
    Row->TryGetStringArrayField(TEXT("unsaved"), Work.Unsaved);
    double Count = 0.0;
    Work.UnsavedCount = Row->TryGetNumberField(TEXT("unsavedCount"), Count) ? static_cast<int32>(Count) : Work.Unsaved.Num();
    const TArray<TSharedPtr<FJsonValue>>* Files = nullptr;
    for (const TSharedPtr<FJsonValue>& Value : Row->TryGetArrayField(TEXT("files"), Files) && Files ? *Files : TArray<TSharedPtr<FJsonValue>>())
    {
        const TSharedPtr<FJsonObject>* File = nullptr;
        FUnsavedPlace Place;
        if (Value.IsValid() && Value->TryGetObject(File) && File && (*File)->TryGetStringField(TEXT("place"), Place.Place) &&
            (*File)->TryGetStringField(TEXT("file"), Place.File))
        {
            Work.Files.Add(Place);
        }
    }
    return Work;
}

TSharedRef<FJsonObject> WriteWork(const FString& Identity, const FClientWork& Work)
{
    const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("identity"), Identity);
    Row->SetStringField(TEXT("lastCallUtc"), Work.LastCallUtc);
    Row->SetStringField(TEXT("runStartUtc"), Work.RunStartUtc);
    Row->SetArrayField(TEXT("unsaved"), McpHandlerUtils::ToJsonStringArray(Work.Unsaved));
    Row->SetNumberField(TEXT("unsavedCount"), Work.UnsavedCount);
    if (Work.Files.Num() > 0)
    {
        TArray<TSharedPtr<FJsonValue>> Files;
        for (const FUnsavedPlace& Place : Work.Files)
        {
            const TSharedRef<FJsonObject> File = MakeShared<FJsonObject>();
            File->SetStringField(TEXT("place"), Place.Place);
            File->SetStringField(TEXT("file"), Place.File);
            Files.Add(MakeShared<FJsonValueObject>(File));
        }
        Row->SetArrayField(TEXT("files"), Files);
    }
    return Row;
}

// A client two gone runs both left: what both took, as of its later call.
void Merge(TMap<FString, FClientWork>& Into, const FString& Identity, const FClientWork& Work)
{
    FClientWork* Had = Into.Find(Identity);
    if (!Had)
    {
        Into.Add(Identity, Work);
        return;
    }
    const int32 Unlisted = FMath::Max(0, Had->UnsavedCount - Had->Unsaved.Num()) + FMath::Max(0, Work.UnsavedCount - Work.Unsaved.Num());
    for (const FString& Place : Work.Unsaved)
    {
        Had->Unsaved.AddUnique(Place);
    }
    Had->UnsavedCount = Had->Unsaved.Num() + Unlisted;
    Had->Unsaved.SetNum(FMath::Min(Had->Unsaved.Num(), MaxPlacesKept));
    if (Work.LastCallUtc > Had->LastCallUtc)
    {
        Had->LastCallUtc = Work.LastCallUtc;
        Had->RunStartUtc = Work.RunStartUtc;
    }
}
} // namespace RestartParts
} // namespace McpChangeJournal
