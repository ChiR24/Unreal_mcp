// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Reflection/McpReflectedInvoke.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCallArgumentsTest, "EngineWire.Reflection.CallArguments",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// An argument under a name the function does not have, or in a list, was dropped: the function ran on the zero value and
// the call answered success.
bool FMcpCallArgumentsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UFunction* Function = AActor::StaticClass()->FindFunctionByName(TEXT("SetActorTickEnabled"));
    const FBoolProperty* Enabled = Function ? CastField<FBoolProperty>(Function->FindPropertyByName(TEXT("bEnabled"))) : nullptr;
    if (!TestTrue(TEXT("AActor::SetActorTickEnabled takes bEnabled"), Enabled != nullptr))
    {
        return false;
    }
    FString Error;
    const auto Arrives = [Function, Enabled, &Error](const TCHAR* Json) -> FString
    {
        Error.Reset();
        TSharedPtr<FJsonObject> Payload;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Json)), Payload);
        TSharedPtr<FJsonObject> Args;
        TArray<TSharedPtr<FJsonValue>> Unset;
        FMcpScopedParamBlock Params(Function);
        if (!McpReadCallArguments(Payload, Function, Args, Error) || !McpBindJsonArgsToParams(Function, Args, Params.Data(), Unset, Error))
        {
            return TEXT("refused");
        }
        return Unset.Num() > 0 ? TEXT("unset") : Enabled->GetPropertyValue_InContainer(Params.Data()) ? TEXT("true") : TEXT("false");
    };
    TestEqual(TEXT("by its name it arrives"), Arrives(TEXT(R"({"arguments": {"bEnabled": true}})")), FString(TEXT("true")));
    TestEqual(TEXT("in a list too"), Arrives(TEXT(R"({"arguments": [true]})")), FString(TEXT("true")));
    TestEqual(TEXT("left out, it is said to be unset"), Arrives(TEXT("{}")), FString(TEXT("unset")));
    TestEqual(TEXT("a name the function does not have is refused"), Arrives(TEXT(R"({"arguments": {"bOn": true}})")), FString(TEXT("refused")));
    TestEqual(TEXT("with what it takes"), Error, FString(TEXT("SetActorTickEnabled takes bEnabled (bool); it was given bOn. Nothing was called.")));
    TestEqual(TEXT("one name too many is refused"), Arrives(TEXT(R"({"arguments": {"bEnabled": true, "Delay": 2}})")), FString(TEXT("refused")));
    TestEqual(TEXT("so is a list that is too long"), Arrives(TEXT(R"({"arguments": [true, 2]})")), FString(TEXT("refused")));
    TestEqual(TEXT("and a bare value"), Arrives(TEXT(R"({"arguments": true})")), FString(TEXT("refused")));
    return true;
}
#endif
