// Copyright (c) 2025 EngineWire Contributors

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAssetListingsTest, "EngineWire.AssetWorkflow.ListingsAsPromised",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What the listings promise and did not do: a search says whether more follows and from where, a list gives every asset
// of its page its file's size and date, and the content sources' filter holds for the project's own plugins too.
bool FMcpAssetListingsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const auto Ask = [this](const TCHAR* Action, const TFunctionRef<void(FJsonObject&)> Fill)
    {
        const FString Id = TEXT("asset-listings-test");
        const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
        Payload->SetStringField(TEXT("action"), Action);
        Fill(*Payload);
        const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&]
        {
            GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_asset"), Payload, nullptr);
        }, false);
        TestTrue(FString::Printf(TEXT("%s answers (%s)"), Action, *Reply.Message), Reply.bSuccess && Reply.Result.IsValid());
        return Reply.Result.IsValid() ? Reply.Result : MakeShared<FJsonObject>();
    };
    const auto Search = [&Ask](const int32 Offset)
    {
        return Ask(TEXT("search_assets"), [Offset](FJsonObject& Params)
        {
            Params.SetStringField(TEXT("path"), TEXT("/Engine/BasicShapes"));
            Params.SetNumberField(TEXT("limit"), 2);
            Params.SetNumberField(TEXT("offset"), Offset);
        });
    };
    const TSharedPtr<FJsonObject> First = Search(0);
    bool bMore = false;
    TestTrue(TEXT("a first page of two says that more follows"), First->TryGetBoolField(TEXT("hasMore"), bMore) && bMore);
    double Next = 0.0, Total = 0.0;
    TestTrue(TEXT("and from where"), First->TryGetNumberField(TEXT("nextOffset"), Next) && Next == 2.0);
    First->TryGetNumberField(TEXT("totalCount"), Total);
    TestTrue(TEXT("the last page says that nothing follows"), Search(FMath::RoundToInt32(Total) - 1)->TryGetBoolField(TEXT("hasMore"), bMore) && !bMore);

    const TSharedPtr<FJsonObject> Listed = Ask(TEXT("list"), [](FJsonObject& Params)
    {
        Params.SetStringField(TEXT("path"), TEXT("/Engine"));
        Params.SetNumberField(TEXT("limit"), 400);
        Params.SetBoolField(TEXT("includeMetadata"), true);
    });
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    int32 Dated = 0;
    if (Listed->TryGetArrayField(TEXT("assets"), Rows))
    {
        for (const TSharedPtr<FJsonValue>& Row : *Rows)
        {
            Dated += Row->AsObject()->HasField(TEXT("modifiedAt")) ? 1 : 0;
        }
    }
    // A few engine packages live in memory alone; the old cap stopped at 256.
    TestTrue(FString::Printf(TEXT("a page of 400 is dated beyond its first 256 assets (%d are)"), Dated), Dated > 300);

    const TSharedPtr<FJsonObject> Sources = Ask(TEXT("list_content_sources"), [](FJsonObject& Params)
    {
        Params.SetStringField(TEXT("sourceRoot"), TEXT("projectPlugins"));
        Params.SetStringField(TEXT("filter"), TEXT("NoPluginGoesByThisName"));
    });
    TestTrue(TEXT("a filter no plugin of the project matches finds none"), Sources->TryGetNumberField(TEXT("totalCount"), Total) && Total == 0.0);
    return true;
}
#endif
