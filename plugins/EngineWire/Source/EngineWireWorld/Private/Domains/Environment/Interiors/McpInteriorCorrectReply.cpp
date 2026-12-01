// Copyright (c) 2025 EngineWire Contributors
//
// compile_interior's corrections as the caller reads them (McpInterior.h): for each, what it loosens or drops, its
// cost, the layout the nav mesh walked, and the call that lays it: this call with the items' place and access and the
// relations as the correction asks them, so the caller picks a finished room instead of editing one by hand.
#include "Domains/Environment/Interiors/McpInterior.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

namespace McpInterior
{
namespace
{
const TCHAR* PlaceWord(EPlace Place)
{
    return Place == EPlace::Wall ? TEXT("wall") : Place == EPlace::Corner ? TEXT("corner") : Place == EPlace::Center ? TEXT("center") : TEXT("any");
}

// The call that lays the correction: Payload with its floor items' place and access, and its floor relations, as asked
// by the corrected room (a relation between two floor items is Spec.Relations in the order given; the rest are kept).
TSharedPtr<FJsonObject> CallFor(const FCorrection& One, const TArray<FAsked>& Asked, const TSharedPtr<FJsonObject>& Payload)
{
    const TSharedPtr<FJsonObject> Call = MakeShared<FJsonObject>(*Payload);
    TArray<TSharedPtr<FJsonValue>> Items;
    const TArray<TSharedPtr<FJsonValue>>* Given = nullptr;
    Payload->TryGetArrayField(TEXT("items"), Given);
    for (int32 Index = 0; Given && Index < Given->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject> Entry = (*Given)[Index]->AsObject();
        const TSharedPtr<FJsonObject> Copy = MakeShared<FJsonObject>(Entry.IsValid() ? *Entry : FJsonObject());
        const int32 Floor = Asked.IsValidIndex(Index) ? Asked[Index].Floor : INDEX_NONE;
        if (One.Spec.Items.IsValidIndex(Floor))
        {
            Copy->SetStringField(TEXT("place"), PlaceWord(One.Spec.Items[Floor].Place));
            Copy->SetStringField(TEXT("access"), One.Spec.Items[Floor].bFront ? TEXT("front") : TEXT("side"));
        }
        Items.Add(MakeShared<FJsonValueObject>(Copy));
    }
    Call->SetArrayField(TEXT("items"), Items);
    TArray<FString> Relations;
    int32 K = 0;
    const auto FloorOf = [&Asked](const FString& Name) {
        const FAsked* Found = Asked.FindByPredicate([&](const FAsked& A) { return A.Name == Name; });
        return Found ? Found->Floor : INDEX_NONE;
    };
    for (const FString& Text : McpGetStringListField(Payload, TEXT("relations"), TEXT("")))
    {
        TArray<FString> Words;
        Text.ParseIntoArrayWS(Words);
        const bool bFloor = Words.Num() >= 3 && FloorOf(Words[0]) != INDEX_NONE && FloorOf(Words[2]) != INDEX_NONE;
        if (!bFloor)
        {
            Relations.Add(Text);
            continue;
        }
        if (One.Relations.IsValidIndex(K) && !One.Relations[K].IsEmpty()) Relations.Add(One.Relations[K]);
        ++K;
    }
    Call->SetArrayField(TEXT("relations"), McpHandlerUtils::ToJsonStringArray(Relations));
    Call->SetNumberField(TEXT("corrections"), 0);
    // The layout the search laid and the nav mesh walked, for the solve to start from: laid again first.
    TArray<TSharedPtr<FJsonValue>> Hint;
    for (int32 I = 0; I < One.Layout.Chosen.Num() && I < One.Spec.Items.Num(); ++I)
    {
        const TSharedPtr<FJsonObject> Pose = MakeShared<FJsonObject>();
        Pose->SetStringField(TEXT("name"), One.Spec.Items[I].Name);
        Pose->SetNumberField(TEXT("turn"), One.Layout.Chosen[I].Turn);
        Pose->SetArrayField(TEXT("corner"), {MakeShared<FJsonValueNumber>(One.Layout.Chosen[I].Corner.X), MakeShared<FJsonValueNumber>(One.Layout.Chosen[I].Corner.Y)});
        Hint.Add(MakeShared<FJsonValueObject>(Pose));
    }
    Call->SetArrayField(TEXT("layoutHint"), Hint);
    Call->RemoveField(TEXT("subAction")); // the gateway's routing, not the caller's
    return Call;
}
} // namespace

void CorrectionsReply(FJsonObject& Result, const TArray<FCorrection>& Found, const TArray<FString>& Tried, const TArray<FAsked>& Asked, const TSharedPtr<FJsonObject>& Payload)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FCorrection& One : Found)
    {
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetArrayField(TEXT("changes"), McpHandlerUtils::ToJsonStringArray(One.Said));
        Row->SetNumberField(TEXT("cost"), One.Cost);
        Row->SetBoolField(TEXT("cheapest"), One.bCheapest);
        Row->SetBoolField(TEXT("minimal"), One.bMinimal);
        Row->SetNumberField(TEXT("reached"), One.Nav.Reached.Num());
        Row->SetNumberField(TEXT("navRounds"), One.Nav.Rounds);
        TArray<TSharedPtr<FJsonValue>> Poses;
        for (int32 I = 0; I < One.Layout.Chosen.Num() && I < One.Spec.Items.Num(); ++I)
        {
            const TSharedPtr<FJsonObject> Pose = MakeShared<FJsonObject>();
            Pose->SetStringField(TEXT("name"), One.Spec.Items[I].Name);
            const FVector2D At = One.Layout.Chosen[I].Foot.Center;
            Pose->SetArrayField(TEXT("center"), {MakeShared<FJsonValueNumber>(FMath::RoundToDouble(At.X)), MakeShared<FJsonValueNumber>(FMath::RoundToDouble(At.Y))});
            Pose->SetNumberField(TEXT("yaw"), FMath::RoundToDouble(FMath::RadiansToDegrees(One.Layout.Chosen[I].Foot.Yaw)));
            Poses.Add(MakeShared<FJsonValueObject>(Pose));
        }
        Row->SetArrayField(TEXT("layout"), Poses);
        Row->SetObjectField(TEXT("call"), CallFor(One, Asked, Payload));
        Out.Add(MakeShared<FJsonValueObject>(Row));
    }
    Result.SetArrayField(TEXT("corrections"), Out);
    Result.SetArrayField(TEXT("correctionsTried"), McpHandlerUtils::ToJsonStringArray(Tried));
}
} // namespace McpInterior
