// Copyright (c) 2025 EngineWire Contributors
// McpEnumResolveTests.cpp: McpResolveEnumByName (McpClassResolve.h) finds an engine enum by its /Script path and by its
// name with or without its E, and a Blueprint enum by its package path, its object path and its name.

#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/EngineTypes.h"
#include "Kismet2/EnumEditorUtils.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpEnumResolveTest, "EngineWire.Foundation.EnumResolve",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpEnumResolveTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const UEnum* Movement = StaticEnum<EMovementMode>();
    TestTrue(TEXT("an engine enum by its /Script path"), McpResolveEnumByName(TEXT("/Script/Engine.EMovementMode")) == Movement);
    TestTrue(TEXT("an engine enum by its name"), McpResolveEnumByName(TEXT("EMovementMode")) == Movement);
    TestTrue(TEXT("an engine enum by its name without the E, in any case"), McpResolveEnumByName(TEXT(" movementmode ")) == Movement);
    TestNull(TEXT("a name no enum has"), McpResolveEnumByName(TEXT("EMcpNoSuchEnumAnywhere")));
    TestNull(TEXT("a path no enum is at"), McpResolveEnumByName(TEXT("/Game/McpNoSuchFolder/E_McpNothing")));
    TestNull(TEXT("nothing"), McpResolveEnumByName(TEXT("  ")));

    // A Blueprint enum as create_enum makes one, in a content package that never reaches disk.
    const FString PackageName = TEXT("/Game/McpEnumResolveTest/E_McpResolveWeapon");
    UPackage* Package = CreatePackage(*PackageName);
    UEnum* Weapon = FEnumEditorUtils::CreateUserDefinedEnum(Package, FName(TEXT("E_McpResolveWeapon")), RF_Public | RF_Standalone | RF_Transient);
    if (TestNotNull(TEXT("the Blueprint enum is made"), Weapon))
    {
        TestTrue(TEXT("a Blueprint enum by its package path"), McpResolveEnumByName(PackageName) == Weapon);
        TestTrue(TEXT("a Blueprint enum by its object path"), McpResolveEnumByName(PackageName + TEXT(".E_McpResolveWeapon")) == Weapon);
        TestTrue(TEXT("a Blueprint enum by its name"), McpResolveEnumByName(TEXT("E_McpResolveWeapon")) == Weapon);
        Weapon->ClearFlags(RF_Public | RF_Standalone);
        Weapon->MarkAsGarbage();
    }
    Package->MarkAsGarbage();
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
