// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Budget/McpBudgetManifest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBudgetManifestTest, "EngineWire.Budget.Manifest",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
bool ParseOk(const TCHAR* Text, McpBudgetManifest::FManifest& Out, TArray<FString>& Errors)
{
    Errors.Reset();
    Out = McpBudgetManifest::FManifest();
    return McpBudgetManifest::Parse(Text, Out, Errors);
}

bool AnyErrorHas(const TArray<FString>& Errors, const TCHAR* Text)
{
    return Errors.ContainsByPredicate([Text](const FString& Error) { return Error.Contains(Text); });
}
} // namespace

// Known answers: a platform override wins over the base budgets, which win over the engine defaults; a budget nobody
// sets is absent; misspelt keys, wrong types, out of range and fractional whole numbers are each named with where they
// are; a newer version and a defaultPlatform the manifest does not list are refused; the written form reads back the same.
bool FMcpBudgetManifestTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpBudgetManifest;
    FManifest Manifest;
    TArray<FString> Errors;

    TestTrue(TEXT("a full manifest parses"), ParseOk(TEXT(R"({"version": 1, "defaultPlatform": "Mobile",
        "budgets": {"frameTimeMs": 16.67, "textureMemoryMB": 2048, "texelsPerMetre": 512, "maxTextureSize": 4096},
        "platforms": {"Mobile": {"frameTimeMs": 33.3, "maxTextureSize": 2048, "allowNanite": false}, "Desktop": {}}})"), Manifest, Errors));
    TestEqual(TEXT("no errors"), Errors.Num(), 0);

    TMap<FString, FValue> Defaults;
    Defaults.Add(TEXT("frameTimeMs"), FValue{1000.0 / 60.0, TEXT("default"), TEXT("60 frames a second")});
    Defaults.Add(TEXT("texelTolerance"), FValue{4.0, TEXT("default"), TEXT("four times")});
    FResolved Resolved;
    FString Error;
    TestTrue(TEXT("the default platform resolves"), Resolve(Manifest, FString(), Defaults, Resolved, Error));
    TestEqual(TEXT("it is the default platform"), Resolved.Platform, FString(TEXT("Mobile")));
    TestEqual(TEXT("the platform's frame time"), Resolved.Find(TEXT("frameTimeMs"))->Value, 33.3);
    TestEqual(TEXT("from the platform"), Resolved.Find(TEXT("frameTimeMs"))->Source, FString(TEXT("platform")));
    TestEqual(TEXT("texture memory from the base budgets"), Resolved.Find(TEXT("textureMemoryMB"))->Source, FString(TEXT("manifest")));
    TestEqual(TEXT("nanite off on the platform"), Resolved.Find(TEXT("allowNanite"))->Value, 0.0);
    TestEqual(TEXT("tolerance from the defaults"), Resolved.Find(TEXT("texelTolerance"))->Source, FString(TEXT("default")));
    TestNull(TEXT("an unset cap is not budgeted"), Resolved.Find(TEXT("maxTrianglesPerMesh")));

    TestTrue(TEXT("a listed platform resolves"), Resolve(Manifest, TEXT("Desktop"), Defaults, Resolved, Error));
    TestEqual(TEXT("an empty platform inherits the base"), Resolved.Find(TEXT("maxTextureSize"))->Value, 4096.0);
    TestNull(TEXT("and nanite stays unbudgeted"), Resolved.Find(TEXT("allowNanite")));
    TestFalse(TEXT("an unlisted platform is refused"), Resolve(Manifest, TEXT("Switch"), Defaults, Resolved, Error));
    TestTrue(TEXT("naming the listed ones"), Error.Contains(TEXT("Desktop, Mobile")) || Error.Contains(TEXT("Mobile, Desktop")));

    FManifest Empty;
    TestTrue(TEXT("no manifest: the defaults"), Resolve(Empty, FString(), Defaults, Resolved, Error));
    TestEqual(TEXT("60 frames a second"), Resolved.Find(TEXT("frameTimeMs"))->Source, FString(TEXT("default")));
    TestEqual(TEXT("nothing else"), Resolved.Values.Num(), 2);

    // The written form: canonical, shortest numbers, and it reads back to the same budgets.
    const FString Text = Serialize(Manifest);
    TestTrue(TEXT("16.67 written as 16.67"), Text.Contains(TEXT("\"frameTimeMs\": 16.67")));
    TestTrue(TEXT("a bool as a bool"), Text.Contains(TEXT("\"allowNanite\": false")));
    TestTrue(TEXT("platforms by name"), Text.Find(TEXT("\"Desktop\":")) < Text.Find(TEXT("\"Mobile\":"))); // keys, not defaultPlatform's value
    FManifest Again;
    TestTrue(TEXT("the written form parses"), ParseOk(*Text, Again, Errors));
    TestEqual(TEXT("and serializes the same"), Serialize(Again), Text);

    TestFalse(TEXT("a misspelt budget"), ParseOk(TEXT(R"({"budgets": {"frameTime": 16}})"), Manifest, Errors));
    TestTrue(TEXT("named with where it is"), AnyErrorHas(Errors, TEXT("budgets.frameTime: not a budget")));
    TestFalse(TEXT("a string for a number"), ParseOk(TEXT(R"({"budgets": {"frameTimeMs": "16"}})"), Manifest, Errors));
    TestTrue(TEXT("says the range"), AnyErrorHas(Errors, TEXT("budgets.frameTimeMs: must be a number from 1 to 1000")));
    TestFalse(TEXT("out of range"), ParseOk(TEXT(R"({"platforms": {"Mobile": {"maxTextureSize": 32768}}})"), Manifest, Errors));
    TestTrue(TEXT("on the platform"), AnyErrorHas(Errors, TEXT("platforms.Mobile.maxTextureSize")));
    TestFalse(TEXT("a fraction for a whole number"), ParseOk(TEXT(R"({"budgets": {"maxShadowCastingLights": 2.5}})"), Manifest, Errors));
    TestFalse(TEXT("a number for a bool"), ParseOk(TEXT(R"({"budgets": {"allowNanite": 1}})"), Manifest, Errors));
    TestFalse(TEXT("a newer version"), ParseOk(TEXT(R"({"version": 2})"), Manifest, Errors));
    TestTrue(TEXT("says to update"), AnyErrorHas(Errors, TEXT("update the plugin")));
    TestFalse(TEXT("an unknown key"), ParseOk(TEXT(R"({"budget": {}})"), Manifest, Errors));
    TestFalse(TEXT("an unlisted default platform"), ParseOk(TEXT(R"({"defaultPlatform": "Mobile"})"), Manifest, Errors));
    TestFalse(TEXT("not JSON"), ParseOk(TEXT("frameTimeMs = 16"), Manifest, Errors));
    TestFalse(TEXT("a bad platform name"), ParseOk(TEXT(R"({"platforms": {"Mobile/Low": {}}})"), Manifest, Errors));
    TestTrue(TEXT("$schema is allowed"), ParseOk(TEXT(R"({"$schema": "x", "budgets": {}})"), Manifest, Errors));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
