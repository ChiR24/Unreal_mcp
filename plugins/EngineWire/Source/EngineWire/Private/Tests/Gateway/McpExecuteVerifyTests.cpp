// McpExecuteVerifyTests.cpp — a write's read-back judged against what it sent (Request/McpExecuteVerify.h): the
// comparison's rules on fixed values, and the receipt stamp (verified, mismatches, nothing when nothing compares).

#include "MCP/Execute/Request/McpExecuteVerify.h"
#include "MCP/Protocol/McpJsonRpcReplyCompaction.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpExecuteVerifyTest,
    "EngineWire.Gateway.ReadBackVerify",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpExecuteVerifyTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using McpExecuteVerify::EMatch;
    auto Json = [](const TCHAR* Text)
    {
        TSharedPtr<FJsonValue> Value;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(TEXT("[")) + Text + TEXT("]")), Value);
        return Value.IsValid() && Value->AsArray().Num() > 0 ? Value->AsArray()[0] : nullptr;
    };
    auto Is = [this, &Json](const TCHAR* What, const TCHAR* Sent, const TCHAR* Back, EMatch Want)
    {
        TestTrue(What, McpExecuteVerify::Compare(Json(Sent), Json(Back)) == Want);
    };
    Is(TEXT("a float read back as stored"), TEXT("0.1"), TEXT("0.100000001"), EMatch::Same);
    Is(TEXT("a clamped number"), TEXT("5000"), TEXT("1000"), EMatch::Differs);
    Is(TEXT("a vector sent as a list"), TEXT("[1,2,3]"), TEXT("{\"X\":1,\"Y\":2,\"Z\":3}"), EMatch::Same);
    Is(TEXT("a rotator sent as a list"), TEXT("[0,90,0]"), TEXT("{\"Pitch\":0,\"Yaw\":90,\"Roll\":0}"), EMatch::Same);
    Is(TEXT("a vector sent by its names, read back as a list"), TEXT("{\"x\":1,\"y\":2,\"z\":3}"), TEXT("[1,2,3]"), EMatch::Same);
    Is(TEXT("one of its numbers did not take"), TEXT("{\"X\":1,\"Y\":2,\"Z\":3}"), TEXT("[1,2,0]"), EMatch::Differs);
    Is(TEXT("struct text against the struct read back"), TEXT("\"(R=0.2,Name=\\\"a, b\\\",On=true,At=(X=1,Y=2,Z=3))\""), TEXT("{\"R\":0.2,\"G\":1,\"Name\":\"a, b\",\"On\":true,\"At\":[1,2,3]}"), EMatch::Same);
    Is(TEXT("a place in it that did not take"), TEXT("\"(At=(X=1,Y=2,Z=3))\""), TEXT("{\"At\":[1,2,4]}"), EMatch::Differs);
    Is(TEXT("a word against a struct cannot be judged"), TEXT("\"Ability.Fire\""), TEXT("{\"TagName\":\"Ability.Fire\"}"), EMatch::Unknown);
    Is(TEXT("a moved vector"), TEXT("[1,2,3]"), TEXT("{\"X\":1,\"Y\":2,\"Z\":0}"), EMatch::Differs);
    Is(TEXT("extra fields read back do not count"), TEXT("{\"X\":1}"), TEXT("{\"X\":1,\"Y\":7}"), EMatch::Same);
    Is(TEXT("an enum with its scope"), TEXT("\"EComponentMobility::Movable\""), TEXT("\"Movable\""), EMatch::Same);
    Is(TEXT("an object path with its name"), TEXT("\"/Game/A/SM_Crate\""), TEXT("\"/Game/A/SM_Crate.SM_Crate\""), EMatch::Same);
    Is(TEXT("a wrapped object path"), TEXT("\"/Game/A/SM_Crate\""), TEXT("\"StaticMesh'/Game/A/SM_Crate.SM_Crate'\""), EMatch::Same);
    Is(TEXT("another asset"), TEXT("\"/Game/A/SM_Crate\""), TEXT("\"/Game/A/SM_Barrel.SM_Barrel\""), EMatch::Differs);
    Is(TEXT("object references inside struct text"), TEXT("\"(Array=((Weight=1.000000,Object=\\\"/Game/M/MI_A.MI_A\\\")))\""),
       TEXT("\"(Array=((Weight=1.000000,Object=\\\"/Script/Engine.MaterialInstanceConstant'/Game/M/MI_A.MI_A'\\\")))\""), EMatch::Same);
    Is(TEXT("another object inside struct text"), TEXT("\"(Array=((Weight=1.000000,Object=\\\"/Game/M/MI_A.MI_A\\\")))\""),
       TEXT("\"(Array=((Weight=1.000000,Object=\\\"/Script/Engine.MaterialInstanceConstant'/Game/M/MI_B.MI_B'\\\")))\""), EMatch::Differs);
    Is(TEXT("a string against a number cannot be judged"), TEXT("\"1\""), TEXT("1"), EMatch::Unknown);
    Is(TEXT("a credential reads back masked, so it cannot be judged"), TEXT("\"s3cr3t\""), TEXT("\"[REDACTED]\""), EMatch::Unknown);
    Is(TEXT("text changed only in case differs"), TEXT("\"Hello there\""), TEXT("\"hello there\""), EMatch::Differs);
    Is(TEXT("text read back as sent"), TEXT("\"Hello there\""), TEXT("\"Hello there\""), EMatch::Same);
    Is(TEXT("an object path in another case is the same object"), TEXT("\"/game/a/sm_crate\""), TEXT("\"/Game/A/SM_Crate.SM_Crate\""), EMatch::Same);
    Is(TEXT("a scoped enum value in another case"), TEXT("\"EComponentMobility::movable\""), TEXT("\"Movable\""), EMatch::Same);
    Is(TEXT("a bare identifier only in another case cannot be judged"), TEXT("\"movable\""), TEXT("\"Movable\""), EMatch::Unknown);
    // Struct text: the read-back prints every field at six decimals, whatever the caller sent.
    Is(TEXT("a colour sent with short numbers"), TEXT("\"(R=0.2,G=0.03,B=0.02,A=0.6)\""), TEXT("\"(R=0.200000,G=0.030000,B=0.020000,A=0.600000)\""), EMatch::Same);
    Is(TEXT("a struct sent with some of its fields"), TEXT("\"(OutlineSize=1,OutlineColor=(R=0.03,G=0.02,B=0.08,A=1.0))\""),
       TEXT("\"(OutlineSize=1,bMiteredCorners=False,OutlineMaterial=None,OutlineColor=(R=0.030000,G=0.020000,B=0.080000,A=1.000000))\""), EMatch::Same);
    Is(TEXT("a struct field that did not take"), TEXT("\"(X=0.0,Y=2.0)\""), TEXT("\"(X=0.000000,Y=3.000000)\""), EMatch::Differs);
    Is(TEXT("a nested field that did not take"), TEXT("\"(OutlineSize=2,OutlineColor=(R=1.0))\""), TEXT("\"(OutlineSize=2,OutlineColor=(R=0.500000,G=0.000000))\""), EMatch::Differs);
    Is(TEXT("true and false whatever their case"), TEXT("\"(bMiteredCorners=true)\""), TEXT("\"(OutlineSize=1,bMiteredCorners=True)\""), EMatch::Same);
    Is(TEXT("a list of numbers"), TEXT("\"(1,2,3)\""), TEXT("\"(1.000000,2.000000,3.000000)\""), EMatch::Same);
    Is(TEXT("a list that came back shorter"), TEXT("\"(1,2,3)\""), TEXT("\"(1.000000,2.000000)\""), EMatch::Differs);
    Is(TEXT("a field the read-back does not print cannot be judged"), TEXT("\"(Width=4)\""), TEXT("\"(Height=2.000000)\""), EMatch::Unknown);
    Is(TEXT("an enum value sent with its scope"), TEXT("\"(Size=2,Mode=EMcpMode::Fast)\""), TEXT("\"(Size=2.000000,Mode=Fast)\""), EMatch::Same);
    Is(TEXT("a comma inside quoted text splits nothing"), TEXT("\"(Text=\\\"a, b\\\",Size=2)\""), TEXT("\"(Text=\\\"a, b\\\",Size=2.000000)\""), EMatch::Same);
    // Plain text may open with a bracket too: read as struct text up to the bracket that closes it, two prompts were one.
    Is(TEXT("a prompt that opens with a bracket"), TEXT("\"(E) Open\""), TEXT("\"(E) Close\""), EMatch::Differs);
    Is(TEXT("a prompt against a struct"), TEXT("\"(X=1)\""), TEXT("\"(X=1) metres\""), EMatch::Differs);
    Is(TEXT("a list cleared that kept its items"), TEXT("\"()\""), TEXT("\"(1.000000,2.000000)\""), EMatch::Differs);
    Is(TEXT("a struct sent with no field says nothing"), TEXT("\"()\""), TEXT("\"(X=1.000000)\""), EMatch::Unknown);
    Is(TEXT("an empty list in a struct prints as nothing"), TEXT("\"(Keys=(),Size=2)\""), TEXT("\"(Keys=,Size=2.000000)\""), EMatch::Same);

    const TSharedPtr<FJsonObject> Behavior = Json(TEXT("{\"readBack\":{\"compare\":{\"value\":\"$params.value\"}}}"))->AsObject();
    const TSharedPtr<FJsonObject> Params = Json(TEXT("{\"propertyName\":\"Intensity\",\"value\":5000}"))->AsObject();
    TSharedPtr<FJsonObject> Receipt = MakeShared<FJsonObject>();
    McpExecuteVerify::Stamp(Behavior, nullptr, Params, Json(TEXT("{\"value\":5000.0}"))->AsObject(), Receipt);
    TestTrue(TEXT("a matching read-back is verified"), Receipt->GetObjectField(TEXT("receipt"))->GetBoolField(TEXT("verified")));

    Receipt = MakeShared<FJsonObject>();
    McpExecuteVerify::Stamp(Behavior, nullptr, Params, Json(TEXT("{\"value\":1000}"))->AsObject(), Receipt);
    const TSharedPtr<FJsonObject> Block = Receipt->GetObjectField(TEXT("receipt"));
    TestFalse(TEXT("a clamped one is not"), Block->GetBoolField(TEXT("verified")));
    TestEqual(TEXT("naming the field"), Block->GetArrayField(TEXT("mismatches"))[0]->AsObject()->GetStringField(TEXT("field")), FString(TEXT("value")));

    Receipt = MakeShared<FJsonObject>();
    McpExecuteVerify::Stamp(Behavior, Json(TEXT("{\"verify\":false}"))->AsObject(), Params, Json(TEXT("{\"value\":1000}"))->AsObject(), Receipt);
    TestFalse(TEXT("verify false skips it"), Receipt->HasField(TEXT("receipt")));
    McpExecuteVerify::Stamp(Behavior, nullptr, Params, Json(TEXT("{\"applied\":2}"))->AsObject(), Receipt);
    TestFalse(TEXT("a reply without the field says nothing"), Receipt->HasField(TEXT("receipt")));

    // A compare entry that does not name "$params.<input>" is not read past its first characters as one.
    Receipt = MakeShared<FJsonObject>();
    McpExecuteVerify::Stamp(Json(TEXT("{\"readBack\":{\"compare\":{\"value\":\"$other..value\"}}}"))->AsObject(), nullptr,
        Json(TEXT("{\"value\":5000}"))->AsObject(), Json(TEXT("{\"value\":1000}"))->AsObject(), Receipt);
    TestFalse(TEXT("a compare entry without the $params. prefix compares nothing"), Receipt->HasField(TEXT("receipt")));

    // set_property's real reply: the value read back is undeclared output, so the projection put it under details.
    McpExecuteVerify::Stamp(Behavior, nullptr, Params, Json(TEXT("{\"saved\":true,\"details\":{\"value\":5000}}"))->AsObject(), Receipt);
    TestTrue(TEXT("a read-back under details is compared"), Receipt->HasField(TEXT("receipt")) &&
        Receipt->GetObjectField(TEXT("receipt"))->GetBoolField(TEXT("verified")));

    // On the wire: the reply's compaction keeps the verdict and the mismatches in the receipt it trims.
    const TSharedPtr<FJsonObject> Reply = Json(TEXT("{\"success\":true,\"operation\":\"execute\",\"data\":{\"value\":1000},"
        "\"receipt\":{\"verified\":false,\"mismatches\":[{\"field\":\"value\",\"sent\":5000,\"readBack\":1000}],\"handles\":[]}}"))->AsObject();
    const TSharedPtr<FJsonObject> Wire = McpJsonRpcReply::MakeCompactReply(Reply);
    const TSharedPtr<FJsonObject>* Kept = nullptr;
    TestTrue(TEXT("the compacted reply keeps verified and mismatches"), Wire.IsValid() && Wire->TryGetObjectField(TEXT("receipt"), Kept) &&
        Kept && (*Kept)->HasField(TEXT("verified")) && (*Kept)->HasField(TEXT("mismatches")));
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
