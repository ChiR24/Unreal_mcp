// find_functions as a call: one request (words, memberClass), or several in searches. A model writing a graph looks up
// every node it will need: recorded runs sent 131 such calls one after the other, up to 15 in a row, where one call can
// ask for them all.
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"

#include "Domains/BlueprintGraph/Discovery/McpBPFunctionFinder.h"

namespace McpBlueprintGraphHandlers
{
namespace
{
constexpr int32 MostAlone = 10;
constexpr int32 MostOfSeveral = 3; // each function is described with its pins: ten of each of twelve would not be read

TArray<TSharedPtr<FJsonValue>> AnswerSearches(const TArray<TSharedPtr<FJsonValue>>& Searches, int32 Most, int32& OutAsked, TArray<FString>& OutMissed)
{
    TArray<TSharedPtr<FJsonValue>> Answers;
    OutAsked = 0;
    for (const TSharedPtr<FJsonValue>& Each : Searches)
    {
        // An entry is {words, memberClass?}, or the words alone as text: three of the first twelve calls wrote it so.
        FString Words, MemberClass;
        const TSharedPtr<FJsonObject>* Asked = nullptr;
        if (Each.IsValid() && Each->TryGetObject(Asked) && Asked)
        {
            Words = GetJsonStringField(*Asked, TEXT("words"));
            MemberClass = GetJsonStringField(*Asked, TEXT("memberClass"));
        }
        else if (!Each.IsValid() || !Each->TryGetString(Words))
        {
            continue;
        }
        TSharedPtr<FJsonObject> Answer = McpHandlerUtils::CreateResultObject();
        Answer->SetStringField(TEXT("words"), Words);
        if (!MemberClass.IsEmpty())
        {
            Answer->SetStringField(TEXT("memberClass"), MemberClass);
        }
        // One that cannot be asked says why in its place; the others are answered.
        FString Message;
        if (!FindBlueprintFunctions(Words, MemberClass, Most, Answer, Message))
        {
            Answer->SetStringField(TEXT("error"), Message);
        }
        else
        {
            ++OutAsked;
            if (Answer->GetArrayField(TEXT("functions")).Num() == 0 && !Answer->HasField(TEXT("nodeHints")))
            {
                OutMissed.Add(TEXT("'") + Words + TEXT("'"));
            }
        }
        Answers.Add(MakeShared<FJsonValueObject>(Answer));
    }
    return Answers;
}
}

bool HandleFindFunctions(FActionContext& Context)
{
    if (Context.SubAction != TEXT("find_functions"))
    {
        return false;
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    FString Message;
    const TArray<TSharedPtr<FJsonValue>>* Searches = nullptr;
    const bool bAlone = !Context.Payload->TryGetArrayField(TEXT("searches"), Searches) || !Searches || Searches->Num() == 0;
    int32 Most = bAlone ? MostAlone : MostOfSeveral;
    Context.Payload->TryGetNumberField(TEXT("limit"), Most);
    Most = FMath::Clamp(Most, 1, MostAlone);
    if (bAlone)
    {
        if (!FindBlueprintFunctions(GetJsonStringField(Context.Payload, TEXT("words")), GetJsonStringField(Context.Payload, TEXT("memberClass")),
                                    Most, Result, Message))
        {
            Context.SendError(Message, TEXT("INVALID_ARGUMENT"));
            return true;
        }
        Context.SendResponse(Message, Result);
        return true;
    }
    // words sent beside the list are one more lookup, the first, as nodeId is beside nodeIds.
    TArray<TSharedPtr<FJsonValue>> All = *Searches;
    if (!GetJsonStringField(Context.Payload, TEXT("words")).IsEmpty())
    {
        All.Insert(MakeShared<FJsonValueObject>(Context.Payload), 0);
    }
    int32 Asked = 0;
    TArray<FString> Missed;
    const TArray<TSharedPtr<FJsonValue>> Answers = AnswerSearches(All, Most, Asked, Missed);
    Result->SetArrayField(TEXT("searches"), Answers);
    if (Asked == 0)
    {
        Context.SendErrorWithDetails(TEXT("None of the searches could be asked: each entry's error says why."), TEXT("INVALID_ARGUMENT"), Result);
        return true;
    }
    Context.SendResponse(FString::Printf(TEXT("%d of %d searches answered, the best %d of each%s."), Asked, Answers.Num(), Most,
                                         Missed.Num() > 0 ? *(TEXT("; no function matched ") + FString::Join(Missed, TEXT(", "))) : TEXT("")),
                         Result);
    return true;
}
}
