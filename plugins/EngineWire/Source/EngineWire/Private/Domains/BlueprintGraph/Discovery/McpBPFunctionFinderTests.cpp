// McpBPFunctionFinderTests.cpp — several function lookups in one find_functions call: each answered as one asked alone is
// (its best three), one that cannot be asked saying why in its place, and a call of nothing but those refused.

#include "Domains/BlueprintGraph/Discovery/McpBPFunctionFinder.h"
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Editor.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBPFunctionFinderTest, "EngineWire.BlueprintGraph.FinderSearches",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpBPFunctionFinderTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpBlueprintGraphHandlers;
    const auto Ask = [](const TCHAR* Json)
    {
        FActionContext Context;
        Context.Subsystem = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
        Context.RequestId = TEXT("finder-searches-test");
        Context.SubAction = TEXT("find_functions");
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Json)), Context.Payload);
        return McpCaptureResponse(Context.RequestId, [&Context] { HandleFindFunctions(Context); }, false);
    };
    const auto First = [](const TSharedPtr<FJsonObject>& Answer, const TCHAR* Field)
    {
        const TArray<TSharedPtr<FJsonValue>>* Functions = nullptr;
        return Answer.IsValid() && Answer->TryGetArrayField(TEXT("functions"), Functions) && Functions->Num() > 0
            ? GetJsonStringField((*Functions)[0]->AsObject(), Field) : FString();
    };

    const FMcpCapturedResponse Alone = Ask(TEXT(R"({"words": "game time"})"));
    TestTrue(*FString::Printf(TEXT("one search is answered (%s)"), *Alone.Message), Alone.bSuccess);
    TestEqual(TEXT("with the game clock first"), First(Alone.Result, TEXT("memberName")), FString(TEXT("GetGameTimeInSeconds")));

    const double Start = FPlatformTime::Seconds();
    const FMcpCapturedResponse Several = Ask(TEXT(R"({"searches": [{"words": "game time"}, {"words": "jump", "memberClass": "Character"},
        {"words": "the a"}, {"words": "jump", "memberClass": "NoSuchClassAnywhere"}, "zzqx vvkj"]})")); // the last one as text alone
    AddInfo(FString::Printf(TEXT("five searches took %.0f ms"), (FPlatformTime::Seconds() - Start) * 1000.0));
    if (!TestTrue(*FString::Printf(TEXT("several are answered (%s)"), *Several.Message), Several.bSuccess))
    {
        return true;
    }
    const TArray<TSharedPtr<FJsonValue>>& Answers = Several.Result->GetArrayField(TEXT("searches"));
    if (!TestEqual(TEXT("one answer a search, in their order"), Answers.Num(), 5))
    {
        return true;
    }
    TestEqual(TEXT("the first as when asked alone"), First(Answers[0]->AsObject(), TEXT("memberName")), FString(TEXT("GetGameTimeInSeconds")));
    TestEqual(TEXT("its best three"), Answers[0]->AsObject()->GetArrayField(TEXT("functions")).Num(), 3);
    TestTrue(TEXT("and that more match"), Answers[0]->AsObject()->GetBoolField(TEXT("hasMore")));
    TestEqual(TEXT("each keeps its own class"), First(Answers[1]->AsObject(), TEXT("target")), FString(TEXT("Character")));
    TestTrue(TEXT("words that say nothing are refused in place"), GetJsonStringField(Answers[2]->AsObject(), TEXT("error")).StartsWith(TEXT("words:")));
    TestTrue(TEXT("and so is a class that is none"), GetJsonStringField(Answers[3]->AsObject(), TEXT("error")).Contains(TEXT("NoSuchClassAnywhere")));
    TestTrue(*FString::Printf(TEXT("the message names the search nothing matched (%s)"), *Several.Message),
             Several.Message.Contains(TEXT("3 of 5")) && Several.Message.Contains(TEXT("'zzqx vvkj'")));

    const FMcpCapturedResponse Beside = Ask(TEXT(R"({"words": "game time", "searches": [{"words": "jump", "memberClass": "Character"}]})"));
    TestTrue(TEXT("words beside the list are one more lookup, the first"), Beside.bSuccess && Beside.Result->GetArrayField(TEXT("searches")).Num() == 2 &&
        First(Beside.Result->GetArrayField(TEXT("searches"))[0]->AsObject(), TEXT("memberName")) == TEXT("GetGameTimeInSeconds"));

    const FMcpCapturedResponse None = Ask(TEXT(R"({"searches": [{"words": "the a"}]})"));
    TestTrue(TEXT("a call none of whose searches can be asked is refused"), !None.bSuccess && None.ErrorCode == TEXT("INVALID_ARGUMENT"));
    return true;
}
#endif
