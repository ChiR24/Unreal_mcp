#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/Reflection/McpPropertyReflectionPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SkyLightComponent.h"
#include "Foundation/BridgeHelpers/Properties/McpPropImportText.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameplayTagContainer.h"
#include "GameplayTagsManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "UObject/EnumProperty.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#include <limits>

namespace
{
UEnum *CreateEnumImportTestEnum()
{
    UEnum *Enum = NewObject<UEnum>(
        GetTransientPackage(), MakeUniqueObjectName(
                                   GetTransientPackage(), UEnum::StaticClass(),
                                   TEXT("McpEnumImportTest")));
    TArray<TPair<FName, int64>> Names = {
        {TEXT("McpEnumImportTest::Negative"), -1},
        {TEXT("McpEnumImportTest::Visible"), 0},
        {TEXT("McpEnumImportTest::Hidden"), 1},
    };
    MCP_SET_ENUMS(Enum, Names, UEnum::ECppForm::EnumClass);
    Enum->SetMetaData(TEXT("DisplayName"), TEXT("Friendly Visible"), 1);
    Enum->SetMetaData(TEXT("Hidden"), TEXT(""), 2);
    return Enum;
}

FEnumProperty *CreateIntEnumProperty(UEnum *Enum)
{
    FEnumProperty *Property =
        new FEnumProperty(Enum, TEXT("McpEnumValue") MCP_PROPERTY_CTOR_FLAGS(RF_Transient));
    Property->SetEnum(Enum);
    Property->AddCppProperty(
        new FIntProperty(Property, TEXT("UnderlyingType") MCP_PROPERTY_CTOR_FLAGS(RF_Transient)));
    return Property;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpPropertyReflectionRejectsInvalidEnumNumbersTest,
    "EngineWire.Reflection.InvalidEnumNumbers",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPropertyReflectionRejectsInvalidEnumNumbersTest::RunTest(const FString &Parameters)
{
    (void)Parameters;
    USkyLightComponent *Component = NewObject<USkyLightComponent>();
    FProperty *SourceTypeProperty =
        FindFProperty<FProperty>(USkyLightComponent::StaticClass(), TEXT("SourceType"));
    if (!TestNotNull(TEXT("Sky light source type property exists"), SourceTypeProperty))
    {
        return false;
    }

    FString Error;
    // Clears Error, applies Value to Property on Container and asserts whether it was accepted.
    auto Expect = [this, &Error](const TCHAR *What, bool bAccepted, void *Container, FProperty *Property,
                                 const TSharedPtr<FJsonValue> &Value)
    {
        Error.Empty();
        const bool bResult = McpPropertyReflection::ApplyJsonValueToProperty(Container, Property, Value, Error);
        bAccepted ? TestTrue(What, bResult) : TestFalse(What, bResult);
    };
    Expect(TEXT("Fractional enum values are rejected"), false, Component, SourceTypeProperty, MakeShared<FJsonValueNumber>(1.5));
    TestTrue(TEXT("Fractional enum error explains the integer requirement"), Error.Contains(TEXT("integer")));

    Expect(TEXT("Out-of-range enum values are rejected"), false, Component, SourceTypeProperty, MakeShared<FJsonValueNumber>(9223372036854775808.0));
    TestTrue(TEXT("Out-of-range enum error explains the int64 requirement"), Error.Contains(TEXT("int64")));

    Expect(TEXT("Valid numeric enum values remain supported"), true, Component, SourceTypeProperty, MakeShared<FJsonValueNumber>(0.0));

    Expect(TEXT("Valid enum names remain supported"), true, Component, SourceTypeProperty, MakeShared<FJsonValueString>(TEXT("SLS_SpecifiedCubemap")));

    Expect(TEXT("Non-finite enum values are rejected"), false, Component, SourceTypeProperty, MakeShared<FJsonValueNumber>(std::numeric_limits<double>::infinity()));

    Expect(TEXT("NaN enum values are rejected"), false, Component, SourceTypeProperty, MakeShared<FJsonValueNumber>(std::numeric_limits<double>::quiet_NaN()));

    Expect(TEXT("Byte-backed enum max sentinels are rejected"), false, Component, SourceTypeProperty, MakeShared<FJsonValueNumber>(static_cast<double>(SLS_MAX)));

    FString EmbeddedNullName(TEXT("SLS_CapturedScene"));
    EmbeddedNullName.GetCharArray().Insert(TEXT('\0'), EmbeddedNullName.Len());
    EmbeddedNullName.Append(TEXT("SLS_MAX"));
    Expect(TEXT("Enum names containing an embedded NUL are rejected"), false, Component, SourceTypeProperty, MakeShared<FJsonValueString>(EmbeddedNullName));
    TestTrue(
        TEXT("Embedded NUL error identifies the invalid string"),
        Error.Contains(TEXT("NUL")));

    const FString UnknownEnumName = FString::Printf(
        TEXT("McpUnknownEnumName_%llu"),
        static_cast<unsigned long long>(FPlatformTime::Cycles64()));
    TestTrue(
        TEXT("Unknown enum fixture starts outside the FName pool"),
        FName(*UnknownEnumName, FNAME_Find).IsNone());
    Expect(TEXT("Unknown enum names are rejected"), false, Component, SourceTypeProperty, MakeShared<FJsonValueString>(UnknownEnumName));
    TestTrue(
        TEXT("Rejected enum names are not added to the FName pool"),
        FName(*UnknownEnumName, FNAME_Find).IsNone());

    UEnum *TestEnum = CreateEnumImportTestEnum();
    FEnumProperty *EnumProperty = CreateIntEnumProperty(TestEnum);
    int32 EnumStorage = 0;

    Expect(TEXT("A visible negative enum value is accepted by name"), true, &EnumStorage, EnumProperty, MakeShared<FJsonValueString>(TEXT("Negative")));
    TestEqual(TEXT("Named negative enum value is stored"), EnumStorage, -1);

    EnumStorage = 0;
    Expect(TEXT("A visible negative enum value is accepted numerically"), true, &EnumStorage, EnumProperty, MakeShared<FJsonValueNumber>(-1.0));
    TestEqual(TEXT("Numeric negative enum value is stored"), EnumStorage, -1);

    Expect(TEXT("Enum display names remain supported"), true, &EnumStorage, EnumProperty, MakeShared<FJsonValueString>(TEXT("Friendly Visible")));
    TestEqual(TEXT("Display-name enum value is stored"), EnumStorage, 0);

    Expect(TEXT("Hidden enum values are rejected"), false, &EnumStorage, EnumProperty, MakeShared<FJsonValueNumber>(1.0));

    const int32 MaxIndex = TestEnum->NumEnums() - 1;
    Expect(TEXT("Generated enum max sentinels are rejected"), false, &EnumStorage, EnumProperty, MakeShared<FJsonValueNumber>(static_cast<double>(TestEnum->GetValueByIndex(MaxIndex))));

    UCharacterMovementComponent *Movement =
        NewObject<UCharacterMovementComponent>();
    FIntProperty *IntProperty = FindFProperty<FIntProperty>(
        UCharacterMovementComponent::StaticClass(),
        TEXT("MaxSimulationIterations"));
    if (!TestNotNull(TEXT("Character movement int property exists"), IntProperty))
    {
        delete EnumProperty;
        return false;
    }
    const int32 OriginalSimulationIterations =
        Movement->MaxSimulationIterations;
    Expect(TEXT("Positive int32 overflow is rejected"), false, Movement, IntProperty, MakeShared<FJsonValueNumber>(2147483648.0));
    TestEqual(
        TEXT("Rejected positive overflow leaves the int property unchanged"),
        Movement->MaxSimulationIterations,
        OriginalSimulationIterations);
    TestTrue(
        TEXT("Positive overflow error identifies the 32-bit requirement"),
        Error.Contains(TEXT("32-bit")));
    Expect(TEXT("Negative int32 overflow strings are rejected"), false, Movement, IntProperty, MakeShared<FJsonValueString>(TEXT("-2147483649")));
    TestEqual(
        TEXT("Rejected negative overflow leaves the int property unchanged"),
        Movement->MaxSimulationIterations,
        OriginalSimulationIterations);
    Expect(TEXT("Valid int32 strings remain supported"), true, Movement, IntProperty, MakeShared<FJsonValueString>(TEXT("42")));
    TestEqual(
        TEXT("Valid int32 value is assigned"),
        Movement->MaxSimulationIterations,
        42);

    FByteProperty *ByteProperty = FindFProperty<FByteProperty>(
        UCharacterMovementComponent::StaticClass(), TEXT("CustomMovementMode"));
    if (!TestNotNull(TEXT("Plain byte property exists"), ByteProperty))
    {
        delete EnumProperty;
        return false;
    }
    TestNull(TEXT("Plain byte property has no enum"), ByteProperty->Enum);
    Expect(TEXT("Fractional plain byte values are rejected"), false, Movement, ByteProperty, MakeShared<FJsonValueNumber>(1.5));
    Expect(TEXT("Malformed plain byte strings are rejected"), false, Movement, ByteProperty, MakeShared<FJsonValueString>(TEXT("12x")));
    Expect(TEXT("Oversized plain byte values are rejected"), false, Movement, ByteProperty, MakeShared<FJsonValueNumber>(9223372036854775808.0));
    Expect(TEXT("Valid plain byte strings remain supported"), true, Movement, ByteProperty, MakeShared<FJsonValueString>(TEXT("255")));
    TestEqual(
        TEXT("Valid plain byte value is assigned"),
        Movement->CustomMovementMode, static_cast<uint8>(255));

    delete EnumProperty;
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpStructAsItsOnlyListTest,
    "EngineWire.Reflection.StructAsItsOnlyList",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A gameplay tag container (a struct holding one list) set from a JSON list or one string, on a GameplayTags class that
// holds one; found by path, as it is not exported.
bool FMcpStructAsItsOnlyListTest::RunTest(const FString &Parameters)
{
    (void)Parameters;
    UClass *Class = FindObject<UClass>(nullptr, TEXT("/Script/GameplayTags.EditableGameplayTagQueryExpression_AnyTagsMatch"));
    FStructProperty *Tags = Class ? FindFProperty<FStructProperty>(Class, TEXT("Tags")) : nullptr;
    if (!TestNotNull(TEXT("a class holding a gameplay tag container"), Tags))
    {
        return false;
    }
    UObject *Holder = NewObject<UObject>(GetTransientPackage(), Class);
    void *Value = Tags->ContainerPtrToValuePtr<void>(Holder);
    const FGameplayTagContainer &Held = *static_cast<FGameplayTagContainer *>(Value);
    const auto List = [](const TArray<FString> &Names)
    {
        TArray<TSharedPtr<FJsonValue>> Items;
        for (const FString &Name : Names) Items.Add(MakeShared<FJsonValueString>(Name));
        return MakeShared<FJsonValueArray>(Items);
    };
    FString Error;
    // The refusal reaches the caller only: the engine's import errors are captured, so nothing is logged (an error
    // logged here fails this test).
    TestEqual(TEXT("an unregistered tag is refused"), ImportStructAsItsOnlyList(Tags, Value, List({TEXT("Mcp.NoSuch.Tag")}), Error), -1);
    TestTrue(TEXT("the refusal says none was taken and why"), Error.Contains(TEXT("took 0 of the 1")) && Error.Contains(TEXT("registered")));
    TestTrue(TEXT("and names the refused value"), Error.Contains(TEXT("Mcp.NoSuch.Tag is not valid there")));
    TestEqual(TEXT("a refused value leaves the container as it was"), Held.Num(), 0);
    FGameplayTagContainer Known;
    UGameplayTagsManager::Get().RequestAllGameplayTags(Known, true);
    if (Known.Num() > 0)
    {
        const FGameplayTag First = Known.GetByIndex(0);
        TestEqual(TEXT("a registered tag as a list"), ImportStructAsItsOnlyList(Tags, Value, List({First.ToString()}), Error), 1);
        TestTrue(TEXT("the container holds it"), Held.HasTagExact(First));
        TestEqual(TEXT("one string is a list of one"), ImportStructAsItsOnlyList(Tags, Value, MakeShared<FJsonValueString>(First.ToString()), Error), 1);
        TestEqual(TEXT("a list with one unregistered tag is refused whole"),
                  ImportStructAsItsOnlyList(Tags, Value, List({First.ToString(), TEXT("Mcp.NoSuch.Tag")}), Error), -1);
        TestTrue(TEXT("naming only the refused one"), Error.Contains(TEXT(": Mcp.NoSuch.Tag is not valid there")) && Error.Contains(TEXT("took 0 of the 2")));
        TestTrue(TEXT("and keeping what it held"), Held.Num() == 1 && Held.HasTagExact(First));
    }
    TestEqual(TEXT("an empty list clears it"), ImportStructAsItsOnlyList(Tags, Value, List({}), Error), 1);
    TestEqual(TEXT("nothing is left"), Held.Num(), 0);
    TestEqual(TEXT("a list of objects is not this shape"), ImportStructAsItsOnlyList(Tags, Value,
        MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueObject>(MakeShared<FJsonObject>())}), Error), 0);
    Holder->MarkAsGarbage();
    return true;
}

#endif
