// Copyright (c) 2025 EngineWire Contributors
//
// A map property as a reply writes it (McpPropertyReflectionMapSet.cpp).

#include "Foundation/Reflection/McpPropertyReflection.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domains/Inventory/McpGenericDataAsset.h"
#include "Dom/JsonObject.h"
#include "MCP/Protocol/McpJsonRpc.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMapEmptyKeyTest, "EngineWire.Reflection.MapEmptyKey",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpMapEmptyKeyTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UMcpGenericDataAsset* Asset = NewObject<UMcpGenericDataAsset>(GetTransientPackage());
    Asset->Properties.Add(TEXT("weight"), TEXT("heavy"));
    Asset->Properties.Add(FString(), TEXT("just added")); // what + in the Details panel makes
    FProperty* Property = FindFProperty<FProperty>(UMcpGenericDataAsset::StaticClass(), TEXT("Properties"));
    if (!TestNotNull(TEXT("the asset has its map"), Property))
    {
        return false;
    }
    const TSharedPtr<FJsonObject> Reply = MakeShared<FJsonObject>();
    Reply->SetField(TEXT("value"), McpPropertyReflection::ExportPropertyToJsonValue(Asset, Property));
    const FString Text = FMcpJsonRpc::JsonToString(Reply); // the engine's writer asserted here before 5.4
    TestTrue(TEXT("the named entry is in the reply"), Text.Contains(TEXT("heavy")));
    TestTrue(TEXT("so is the one with no key yet"), Text.Contains(TEXT("just added")));
    return true;
}
#endif
