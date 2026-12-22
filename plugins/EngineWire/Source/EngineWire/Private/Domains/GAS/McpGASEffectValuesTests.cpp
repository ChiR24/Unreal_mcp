#include "Domains/GAS/McpGASActionRouting.h"
#include "Domains/GAS/McpGASRequestContext.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "GameplayEffect.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
// A manage_gas call on the effect Name in Folder, answered here instead of sent.
FMcpCapturedResponse EffectCall(const FString& Folder, const TCHAR* Name, const TCHAR* Action, const TCHAR* Params)
{
    using namespace McpGASHandlers;
    TSharedPtr<FJsonObject> Payload;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Params)), Payload);
    const FString Id = TEXT("gas-effect-values-test");
    const FGASRequestContext Context{GEditor->GetEditorSubsystem<UEngineWireSubsystem>(), Id, nullptr, Payload, Name, Folder, Folder / Name, FString()};
    return McpCaptureResponse(Id, [&]
    {
        HandleGASEffectsMagnitude(Context, Action) || HandleGASEffectModifiers(Context, Action) || HandleGASModifierMagnitude(Context, Action);
    }, false);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGASEffectValuesTest, "EngineWire.GAS.EffectValues",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What a call leaves out of a Gameplay Effect stays as it is or is refused: a call that sent only executeOnApplication made a
// lasting effect Instant, and a missing duration or magnitude was written as 0 and answered as done.
bool FMcpGASEffectValuesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    // Under /Game: an edit answers success only once its asset is saved, and nothing under /Temp ever is.
    const FString Folder = TEXT("/Game/McpGASEffectValues_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const TCHAR* Burn = TEXT("GE_Burn");
    ON_SCOPE_EXIT
    {
        if (UPackage* Package = FindPackage(nullptr, *(Folder / Burn)))
        {
            Package->SetDirtyFlag(false);
            Package->MarkAsGarbage();
        }
        IFileManager::Get().DeleteDirectory(*FPaths::GetPath(FPackageName::LongPackageNameToFilename(Folder / Burn)), false, true);
    };
    const auto Ask = [&Folder, Burn](const TCHAR* Action, const TCHAR* Params) { return EffectCall(Folder, Burn, Action, Params); };
    const FString Refused = TEXT("INVALID_ARGUMENT");

    TestEqual(TEXT("a lasting effect with no duration is not made"),
              Ask(TEXT("create_gameplay_effect"), TEXT(R"({"durationType": "HasDuration"})")).ErrorCode, Refused);
    const FMcpCapturedResponse Made = Ask(TEXT("create_gameplay_effect"), TEXT(R"({"duration": 5, "period": 1})"));
    if (!TestTrue(FString::Printf(TEXT("with one it is (%s)"), *Made.Message), Made.bSuccess))
    {
        return false;
    }
    const FMcpCapturedResponse Flag = Ask(TEXT("set_effect_duration"), TEXT(R"({"executeOnApplication": false})"));
    TestTrue(FString::Printf(TEXT("the flag alone is set (%s)"), *Flag.Message), Flag.bSuccess);
    TestEqual(TEXT("the effect still lasts"), Flag.Result.IsValid() ? Flag.Result->GetStringField(TEXT("durationType")) : FString(), FString(TEXT("HasDuration")));
    TestEqual(TEXT("as long as before"), Flag.Result.IsValid() ? Flag.Result->GetNumberField(TEXT("duration")) : 0.0, 5.0);
    // A length its caller sets has no number to read back: it was answered as 0, with verifiedOnCompiledClass true.
    const UBlueprint* Effect = LoadObject<UBlueprint>(nullptr, *FString::Printf(TEXT("%s/%s.%s"), *Folder, Burn, Burn));
    UGameplayEffect* Defaults = Effect && Effect->GeneratedClass ? Cast<UGameplayEffect>(Effect->GeneratedClass->GetDefaultObject()) : nullptr;
    if (TestNotNull(TEXT("the effect's defaults"), Defaults))
    {
        FSetByCallerFloat ByCaller;
        ByCaller.DataName = TEXT("Length");
        Defaults->DurationMagnitude = FGameplayEffectModifierMagnitude(ByCaller);
        const FMcpCapturedResponse Unread = Ask(TEXT("set_effect_duration"), TEXT(R"({"period": 2})"));
        TestTrue(FString::Printf(TEXT("the period of an effect whose caller sets its length is set (%s)"), *Unread.Message), Unread.bSuccess);
        TestFalse(TEXT("and no length is answered for it"), Unread.Result.IsValid() && Unread.Result->HasField(TEXT("duration")));
    }
    const FMcpCapturedResponse Endless = Ask(TEXT("set_effect_duration"), TEXT(R"({"durationType": "Infinite", "duration": 3})"));
    TestTrue(TEXT("a duration an endless effect cannot have is named, not answered as its own"),
             Endless.bSuccess && Endless.Result.IsValid() && !Endless.Result->HasField(TEXT("duration")) && Endless.Result->HasField(TEXT("warnings")));
    TestTrue(TEXT("asked to be instant it is"), Ask(TEXT("set_effect_duration"), TEXT(R"({"durationType": "Instant"})")).bSuccess);
    TestEqual(TEXT("and to last again it needs a duration"),
              Ask(TEXT("set_effect_duration"), TEXT(R"({"durationType": "HasDuration"})")).ErrorCode, Refused);

    const FMcpCapturedResponse Added = Ask(TEXT("add_effect_modifier"),
                                           TEXT(R"({"targetAttribute": "AbilitySystemTestAttributeSet.Mana", "modifierMagnitude": -10})"));
    TestTrue(FString::Printf(TEXT("targetAttribute names the attribute as attributeName does (%s)"), *Added.Message), Added.bSuccess);
    TestEqual(TEXT("a fixed magnitude needs its value"), Ask(TEXT("set_modifier_magnitude"), TEXT(R"({"modifierIndex": 0})")).ErrorCode, Refused);
    return true;
}
#endif
