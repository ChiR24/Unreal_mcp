// McpExecuteBudgetTests.cpp — options.maxReplyChars on fixed JSON (Request/McpExecuteBudget.h): its bounds, the
// details-first rung and the string-cutting rung. The paging rung is the gateway's own pager (ResultPages tests).

#include "MCP/Execute/Request/McpExecuteBudget.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonValue.h"
#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Execute/McpNativeReceiptRedaction.h"
#include "MCP/Gateway/McpNativeGatewayExecuteReceiptBuild.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpExecuteBudgetTest,
    "EngineWire.Gateway.ReplyBudget.Rungs",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpExecuteBudgetTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    auto Options = [](const TSharedPtr<FJsonValue>& Value)
    {
        const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
        Out->SetField(TEXT("maxReplyChars"), Value);
        return Out;
    };
    FMcpSemanticError Error;
    TestTrue(TEXT("no budget is valid"), McpExecuteBudget::Validate(MakeShared<FJsonObject>(), Error));
    TestTrue(TEXT("1000 is valid"), McpExecuteBudget::Validate(Options(MakeShared<FJsonValueNumber>(1000)), Error));
    TestTrue(TEXT("600 is read as 1000"), McpExecuteBudget::Validate(Options(MakeShared<FJsonValueNumber>(600)), Error) && McpExecuteBudget::Of(Options(MakeShared<FJsonValueNumber>(600))) == 1000);
    TestEqual(TEXT("and too large a number as 100000"), McpExecuteBudget::Of(Options(MakeShared<FJsonValueNumber>(1e12))), 100000);
    TestFalse(TEXT("0 is not valid"), McpExecuteBudget::Validate(Options(MakeShared<FJsonValueNumber>(0)), Error));
    TestFalse(TEXT("a fraction is not"), McpExecuteBudget::Validate(Options(MakeShared<FJsonValueNumber>(4000.5)), Error));
    TestFalse(TEXT("text is not"), McpExecuteBudget::Validate(Options(MakeShared<FJsonValueString>(TEXT("4000"))), Error));
    TestEqual(TEXT("Of reads it"), McpExecuteBudget::Of(Options(MakeShared<FJsonValueNumber>(4000))), 4000);

    // A 50k reply: a long code string, bulky details and a short list.
    const TSharedPtr<FJsonObject> Details = MakeShared<FJsonObject>();
    Details->SetStringField(TEXT("log"), FString::ChrN(20000, TEXT('d')));
    const TSharedPtr<FJsonObject> Reply = MakeShared<FJsonObject>();
    Reply->SetBoolField(TEXT("success"), true);
    Reply->SetStringField(TEXT("code"), FString::ChrN(30000, TEXT('c')));
    Reply->SetObjectField(TEXT("details"), Details);
    TArray<FString> Cuts;
    TestTrue(TEXT("under budget nothing goes"), McpExecuteBudget::DropExtras(Reply, nullptr, 100000, Cuts) == Reply && Cuts.Num() == 0);

    const TSharedPtr<FJsonObject> Schema = MakeShared<FJsonObject>();
    Schema->SetArrayField(TEXT("required"), {MakeShared<FJsonValueString>(TEXT("details"))});
    McpExecuteBudget::DropExtras(Reply, Schema, 4000, Cuts);
    TestEqual(TEXT("a required details stays"), Cuts.Num(), 0);

    TSharedPtr<FJsonObject> Trimmed = McpExecuteBudget::DropExtras(Reply, nullptr, 4000, Cuts);
    TestFalse(TEXT("details dropped"), Trimmed->HasField(TEXT("details")));
    TestTrue(TEXT("on a copy"), Reply->HasField(TEXT("details")));
    TestTrue(TEXT("and named"), Cuts.Num() == 1 && Cuts[0] == TEXT("dropped details"));

    TestTrue(TEXT("long strings cut until it fits"), McpExecuteBudget::CutStrings(Trimmed, 4000, Cuts));
    TestFalse(TEXT("so it is under the budget"), McpSerializedResultExceeds(Trimmed, 4000));
    TestTrue(TEXT("the cut string says how much went"), Trimmed->GetStringField(TEXT("code")).EndsWith(TEXT("[29000 more characters cut]")));
    TestTrue(TEXT("the cut is named with its field"), Cuts.Num() == 2 && Cuts[1].Contains(TEXT("code (30000 characters)")));
    TestEqual(TEXT("the original is untouched"), Reply->GetStringField(TEXT("code")).Len(), 30000);
    // Where paging the lists makes it fit, a text is cut no shorter than that: beside a long list it kept 200 characters.
    TSharedPtr<FJsonObject> Beside = MakeShared<FJsonObject>();
    Beside->SetStringField(TEXT("code"), FString::ChrN(30000, TEXT('c')));
    TestTrue(TEXT("cut and paged, it fits"), McpExecuteBudget::CutStrings(Beside, 6000, Cuts, []() { return true; }));
    TestTrue(TEXT("with its first 8000 characters"), Beside->GetStringField(TEXT("code")).EndsWith(TEXT("[22000 more characters cut]")));
    // A picture rides in its own content block: the receipt adds its length to the ceiling, and no rung cuts it.
    const FString Picture = FString::ChrN(40000, TEXT('A'));
    TSharedPtr<FJsonObject> Framed = MakeShared<FJsonObject>();
    Framed->SetStringField(TEXT("imageBase64"), Picture);
    Framed->SetStringField(TEXT("code"), FString::ChrN(30000, TEXT('c')));
    TArray<FString> FramedCuts;
    TestTrue(TEXT("the text beside a picture is cut to fit"), McpExecuteBudget::CutStrings(Framed, 4000 + Picture.Len(), FramedCuts));
    TestTrue(TEXT("the picture is whole"), Framed->GetStringField(TEXT("imageBase64")) == Picture);
    TestTrue(TEXT("and no cut names it"), FramedCuts.Num() == 1 && !FramedCuts[0].Contains(TEXT("imageBase64")));
    TestFalse(TEXT("a ceiling the picture alone passes is not met by cutting it"), McpExecuteBudget::CutStrings(Framed, 4000, FramedCuts));

    // The rung for a call that ran, when nothing else fits it: its largest fields go, never one the contract requires.
    TArray<TSharedPtr<FJsonValue>> Numbers; // no string to cut: 2000 numbers come to some 9000 characters
    for (int32 Index = 0; Index < 2000; ++Index)
    {
        Numbers.Add(MakeShared<FJsonValueNumber>(Index));
    }
    const TSharedPtr<FJsonObject> Proof = MakeShared<FJsonObject>();
    Proof->SetArrayField(TEXT("samples"), Numbers);
    TSharedPtr<FJsonObject> Wrote = MakeShared<FJsonObject>();
    Wrote->SetBoolField(TEXT("success"), true);
    Wrote->SetStringField(TEXT("assetPath"), TEXT("/Game/Rigs/CR_Hero"));
    Wrote->SetObjectField(TEXT("proof"), Proof);
    Wrote->SetArrayField(TEXT("modules"), TArray<TSharedPtr<FJsonValue>>(Numbers.GetData(), 400));
    const TSharedPtr<FJsonObject> Contract = MakeShared<FJsonObject>();
    Contract->SetArrayField(TEXT("required"), {MakeShared<FJsonValueString>(TEXT("assetPath"))});
    const TSharedPtr<FJsonObject> Before = Wrote;
    TArray<FString> Left;
    TestTrue(TEXT("a reply fits once its largest fields are left out"), McpExecuteBudget::DropLargest(Wrote, Contract, 1000, Left));
    TestTrue(TEXT("the verdict and what the contract requires stay"), Wrote->HasField(TEXT("success")) && Wrote->HasField(TEXT("assetPath")) && Wrote->Values.Num() == 2);
    TestTrue(TEXT("the largest went first, each named with its size"),
        Left.Num() == 2 && Left[0].StartsWith(TEXT("left out proof (")) && Left[1].StartsWith(TEXT("left out modules (")));
    TestTrue(TEXT("on a copy, as the other rungs"), Before->HasField(TEXT("proof")));
    TSharedPtr<FJsonObject> Stuck = MakeShared<FJsonObject>();
    Stuck->SetStringField(TEXT("assetPath"), FString::ChrN(5000, TEXT('p')));
    TestFalse(TEXT("what must stay and is too large by itself still refuses a read"), McpExecuteBudget::DropLargest(Stuck, Contract, 1000, Left, true));
    TestTrue(TEXT("a call that ran is answered with it cut"), McpExecuteBudget::DropLargest(Stuck, Contract, 1000, Left) &&
             Stuck->GetStringField(TEXT("assetPath")).Len() < 1000 && Left.Last().StartsWith(TEXT("cut 1 string(s) to ")));
    TSharedPtr<FJsonObject> Seen = MakeShared<FJsonObject>();
    Seen->SetStringField(TEXT("imageBase64"), TEXT("QUJD"));
    Seen->SetObjectField(TEXT("proof"), Proof);
    TestTrue(TEXT("a read left with its picture has answered"), McpExecuteBudget::DropLargest(Seen, nullptr, 1000, Left, true) && Seen->Values.Num() == 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpExecuteBudgetReceiptTest,
    "EngineWire.Gateway.ReplyBudget.Receipt",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpExecuteBudgetReceiptTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    // A reply no rung shrinks (2000 numbers under one object, no list to page) under a 1000-character ceiling, through
    // the receipt builder itself: the call is answered without the field that did not fit, a read with how to get it;
    // a read that would hold nothing then is refused, naming real fields to keep.
    auto Typed = [](const TCHAR* Type)
    {
        const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
        Out->SetStringField(TEXT("type"), Type);
        return Out;
    };
    const TSharedPtr<FJsonObject> Properties = MakeShared<FJsonObject>();
    Properties->SetObjectField(TEXT("assetPath"), Typed(TEXT("string")));
    Properties->SetObjectField(TEXT("chains"), Typed(TEXT("number")));
    Properties->SetObjectField(TEXT("modules"), Typed(TEXT("array")));
    Properties->SetObjectField(TEXT("proof"), Typed(TEXT("object")));
    const TSharedPtr<FJsonObject> Schema = Typed(TEXT("object"));
    Schema->SetObjectField(TEXT("properties"), Properties);
    TArray<TSharedPtr<FJsonValue>> Numbers;
    for (int32 Index = 0; Index < 2000; ++Index)
    {
        Numbers.Add(MakeShared<FJsonValueNumber>(Index));
    }
    const TSharedPtr<FJsonObject> Proof = MakeShared<FJsonObject>();
    Proof->SetArrayField(TEXT("samples"), Numbers);
    const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    Result->SetBoolField(TEXT("success"), true);
    Result->SetStringField(TEXT("assetPath"), TEXT("/Game/Rigs/CR_Hero"));
    Result->SetNumberField(TEXT("chains"), 18);
    Result->SetObjectField(TEXT("proof"), Proof);
    FMcpReceiptContext Context;
    Context.Shape = MakeShared<FJsonObject>();
    Context.Shape->SetNumberField(TEXT("maxReplyChars"), 1000);
    const TArray<TSharedPtr<FJsonValue>>* Trimmed = nullptr;
    const TSharedPtr<FJsonObject> Most = McpBuildGatewayExecuteReceipt(TEXT("asset.query_asset"), Schema, Context, true, TEXT("read"), Result, FString());
    TestTrue(TEXT("a read is answered with what fits"), McpReceiptSucceeded(Most));
    TestTrue(TEXT("and how to read the rest"), Most->TryGetArrayField(TEXT("cuts"), Trimmed) && Trimmed && Trimmed->Num() == 1 &&
        (*Trimmed)[0]->AsString().StartsWith(TEXT("left out proof (")) && (*Trimmed)[0]->AsString().Contains(TEXT("options.select [\"proof\"]")));
    // A pick inside the field that was left out named it right: four warnings said that a graph's nodes had no title.
    Context.Shape->SetArrayField(TEXT("select"), {MakeShared<FJsonValueString>(TEXT("proof.samples"))});
    const TSharedPtr<FJsonObject> Picked = McpBuildGatewayExecuteReceipt(TEXT("asset.query_asset"), Schema, Context, true, TEXT("read"), Result, FString());
    FString Said;
    FJsonSerializer::Serialize(Picked.ToSharedRef(), TJsonWriterFactory<>::Create(&Said));
    TestTrue(FString::Printf(TEXT("a pick inside what was left out is no wrong name (%s)"), *Said), Said.Contains(TEXT("left out proof (")) && !Said.Contains(TEXT("options.select path")));
    Context.Shape->RemoveField(TEXT("select"));
    const TSharedPtr<FJsonObject> Alone = MakeShared<FJsonObject>();
    Alone->SetBoolField(TEXT("success"), true);
    Alone->SetObjectField(TEXT("proof"), Proof);
    const TSharedPtr<FJsonObject> Read = McpBuildGatewayExecuteReceipt(TEXT("asset.query_asset"), Schema, Context, true, TEXT("read"), Alone, FString());
    FString Code;
    Read->TryGetStringField(TEXT("errorCode"), Code);
    TestEqual(TEXT("a read that would hold nothing is refused"), Code, FString(TEXT("RESULT_TOO_LARGE")));
    const TArray<TSharedPtr<FJsonValue>>* Suggestions = nullptr;
    if (TestTrue(TEXT("with suggestions"), Read->TryGetArrayField(TEXT("suggestions"), Suggestions) && Suggestions && Suggestions->Num() >= 2))
    {
        TestTrue(TEXT("the first names real fields to keep"), (*Suggestions)[0]->AsString().Contains(TEXT("options.select [\"assetPath\", \"chains\"]")));
        TestTrue(TEXT("the second a real list to count"), (*Suggestions)[1]->AsString().Contains(TEXT("{\"field\": \"modules\"}")));
    }
    const TSharedPtr<FJsonObject> Wrote = McpBuildGatewayExecuteReceipt(TEXT("animation_physics.assemble_modular_rig"), Schema, Context, true, TEXT("built"), Result, FString());
    TestTrue(TEXT("a call that changes something is answered"), McpReceiptSucceeded(Wrote));
    const TArray<TSharedPtr<FJsonValue>>* Cuts = nullptr;
    TestTrue(TEXT("with what it left out named"), Wrote->TryGetArrayField(TEXT("cuts"), Cuts) && Cuts && Cuts->Num() == 1 && (*Cuts)[0]->AsString().StartsWith(TEXT("left out proof (")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFileDataReceiptTest, "EngineWire.Gateway.JsonFileData",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpFileDataReceiptTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FMcpCapabilityRecord* Record = FMcpCanonicalRecordIndex::Get().FindById(TEXT("system_control.read_output_file"));
    if (!TestNotNull(TEXT("the file read contract"), Record)) return false;
    const TSharedPtr<FJsonObject>& Schema = Record->OutputSchema;
    const TSharedPtr<FJsonObject> File = MakeShared<FJsonObject>();
    File->SetBoolField(TEXT("success"), false);
    File->SetStringField(TEXT("path"), TEXT("original"));
    File->SetStringField(TEXT("text"), TEXT("not metadata"));
    const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    Result->SetStringField(TEXT("kind"), TEXT("json"));
    Result->SetStringField(TEXT("path"), TEXT("Saved/Imports/data.json"));
    Result->SetObjectField(TEXT("data"), File);
    const auto Receipt = McpBuildGatewayExecuteReceipt(TEXT("system_control.read_output_file"), Schema, FMcpReceiptContext(), true, TEXT("read"), Result, FString());
    const TSharedPtr<FJsonObject>* Out = nullptr;
    const TSharedPtr<FJsonObject>* Value = nullptr;
    TestTrue(TEXT("the file is a value, not a verdict or a source of metadata"), McpReceiptSucceeded(Receipt) &&
        Receipt->TryGetObjectField(TEXT("data"), Out) && Out && !(*Out)->HasField(TEXT("text")) &&
        (*Out)->TryGetObjectField(TEXT("data"), Value) && Value && (*Value)->GetStringField(TEXT("path")) == TEXT("original") &&
        !(*Value)->GetBoolField(TEXT("success")) && (*Out)->GetStringField(TEXT("path")) == TEXT("Saved/Imports/data.json"));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
