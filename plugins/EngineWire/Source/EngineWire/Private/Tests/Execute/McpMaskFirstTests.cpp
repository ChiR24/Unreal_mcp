// McpMaskFirstTests.cpp — a credential known only by the name beside it ({name: "ApiToken", defaultValue: ...}) leaves
// masked however the caller shapes the reply: whole, by options.select, by options.aggregate, and from the kept table
// system_control query_result reads.

#include "Testing/McpIsolatedTest.h"
#include "MCP/Gateway/McpNativeGatewayExecuteReceiptBuild.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Execute/Results/McpResultQuery.h"
#include "Foundation/BridgeHelpers/Security/McpSecretMask.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpMaskFirstTest,
    "EngineWire.Execute.MaskFirst",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpMaskFirstTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    const TCHAR* const Credential = TEXT("s3cr3t-value-9f2");
    auto Parse = [](const FString& Text)
    {
        TSharedPtr<FJsonObject> Out;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Out);
        return Out;
    };
    auto Print = [](const TSharedPtr<FJsonObject>& Object)
    {
        FString Out;
        FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Out));
        return Out;
    };
    // The credential comes last of 200 rows, so it is on no first page: a kept table held it as the handler gave it.
    auto Listing = [&](int32 Plain)
    {
        TArray<FString> Rows;
        for (int32 Index = 0; Index < Plain; ++Index)
        {
            Rows.Add(FString::Printf(TEXT("{\"name\":\"Speed%d\",\"defaultValue\":\"%d\"}"), Index, Index));
        }
        Rows.Add(FString::Printf(TEXT("{\"name\":\"ApiToken\",\"defaultValue\":\"%s\"}"), Credential));
        return Parse(FString::Printf(TEXT("{\"success\":true,\"properties\":[%s]}"), *FString::Join(Rows, TEXT(","))));
    };
    const TSharedPtr<FJsonObject> Schema = Parse(TEXT("{\"type\":\"object\",\"properties\":{\"properties\":{\"type\":\"array\"}}}"));
    auto Reply = [&](const TSharedPtr<FJsonObject>& Result, const FString& Shape, const FString& Aggregate, const FMcpPageOwner* Owner)
    {
        FMcpReceiptContext Context;
        Context.Shape = Shape.IsEmpty() ? nullptr : Parse(Shape);
        Context.Aggregate = Aggregate.IsEmpty() ? nullptr : Parse(Aggregate);
        if (Owner) Context.PageOwner = MakeShared<FMcpPageOwner>(*Owner);
        return McpBuildGatewayExecuteReceipt(TEXT("inspect.inspect_class"), Schema, Context, true, TEXT("read"), Result, FString());
    };
    const FString Whole = Print(Reply(Listing(3), FString(), FString(), nullptr));
    TestTrue(TEXT("the reply is the listing"), Whole.Contains(TEXT("ApiToken")) && Whole.Contains(TEXT("Speed1")));
    TestFalse(TEXT("whole"), Whole.Contains(Credential));
    const FString Selected = Print(Reply(Listing(3), TEXT("{\"select\":[\"properties.defaultValue\"]}"), FString(), nullptr));
    TestTrue(TEXT("select kept the values alone"), Selected.Contains(TEXT("defaultValue")) && !Selected.Contains(TEXT("Speed1")));
    TestFalse(TEXT("selected without its name"), Selected.Contains(Credential));
    TestFalse(TEXT("counted by its value"), Print(Reply(Listing(3), FString(), TEXT("{\"field\":\"properties\",\"groupBy\":\"defaultValue\"}"), nullptr)).Contains(Credential));

    FMcpPageOwner Owner;
    Owner.Principal = TEXT("mask-first-test");
    Owner.CapabilityId = TEXT("inspect.inspect_class");
    const TSharedPtr<FJsonObject> Paged = Reply(Listing(200), FString(), FString(), &Owner);
    const TSharedPtr<FJsonObject>* Page = nullptr;
    FString Handle, Code, Error;
    if (!TestTrue(TEXT("a long listing pages and names its table"), Paged->TryGetObjectField(TEXT("page"), Page) && Page && (*Page)->TryGetStringField(TEXT("handle"), Handle)))
    {
        return false;
    }
    const TSharedPtr<const McpResultTables::FTable> Table = McpResultTables::Find(Handle, Owner.Principal, Code);
    McpResultQuery::FQuery Query;
    const TSharedPtr<FJsonObject> Answer = MakeShared<FJsonObject>();
    if (TestTrue(TEXT("the table is held"), Table.IsValid()) &&
        TestTrue(TEXT("and queried"), McpResultQuery::Parse(Parse(TEXT("{\"where\":[{\"field\":\"name\",\"op\":\"eq\",\"value\":\"ApiToken\"}],\"fields\":[\"defaultValue\"]}")), Query, Error)
            && McpResultQuery::Run(Query, *Table, nullptr, Answer, Error)))
    {
        TestEqual(TEXT("one row matches"), static_cast<int32>(Answer->GetNumberField(TEXT("matched"))), 1);
        TestFalse(TEXT("queried without its name"), Print(Answer).Contains(Credential));
    }
    McpResultTables::Reset();

    // A write answers with what the property held before, the journal with from and to: values too, beside its name.
    const TSharedPtr<FJsonObject> Changes = Parse(FString::Printf(TEXT("{\"wrote\":{\"propertyName\":\"ApiKey\",\"before\":\"%s\"},")
        TEXT("\"journal\":[{\"property\":\"ApiKey\",\"from\":\"%s\",\"to\":\"%s\"}],\"variable\":{\"name\":\"ApiKey\",\"default\":\"%s\"},")
        TEXT("\"moved\":{\"name\":\"SecretDoor\",\"from\":\"/Game/Old\",\"to\":\"/Game/New\"}}"), Credential, Credential, Credential, Credential));
    McpMaskSecretsDeep(Changes);
    const FString Changed = Print(Changes);
    TestFalse(TEXT("an old, new or default value of a credential"), Changed.Contains(Credential));
    TestTrue(TEXT("an asset whose name reads as one keeps its paths"), Changes->GetObjectField(TEXT("moved"))->GetStringField(TEXT("to")) == TEXT("/Game/New"));
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
