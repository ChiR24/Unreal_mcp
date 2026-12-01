// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Performance/ShipReadiness/McpShipReadiness.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DeviceProfiles/DeviceProfile.h"
#include "DeviceProfiles/DeviceProfileManager.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureLODSettings.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpShipReadinessCookTest, "EngineWire.Performance.ShipReadinessCook",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpShipReadinessCookTest::RunTest(const FString&)
{
    // The settings the audit cooks with: the Android profile's for mobile, the engine's own for WebGPU.
    UDeviceProfile* Android = UDeviceProfileManager::Get().FindProfile(TEXT("Android"), false);
    const UTextureLODSettings* Global = McpShipReadiness::EngineTextureSettings();
    TestNotNull(TEXT("the editor loads the Android device profile"), Android);
    if (!TestNotNull(TEXT("the engine's texture LOD settings"), Global) || !TestTrue(TEXT("they hold every group"), Global->TextureLODGroups.Num() > TEXTUREGROUP_World))
    {
        return false;
    }

    UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
    Texture->Source.Init(4096, 2048, 1, 1, TSF_BGRA8);
    Texture->LODGroup = TEXTUREGROUP_World;
    UTextureLODSettings* Settings = NewObject<UTextureLODSettings>(GetTransientPackage(), NAME_None, RF_Transient);
    Settings->TextureLODGroups = Global->TextureLODGroups;
    FTextureLODGroup& World = Settings->TextureLODGroups[TEXTUREGROUP_World];

    TestEqual(TEXT("no settings: the source's longest side"), McpShipReadiness::CookedSide(*Texture, nullptr), 4096);
    TestEqual(TEXT("the engine's defaults keep it"), McpShipReadiness::CookedSide(*Texture, Settings), 4096);
    World.MaxLODSize = 1024;
    TestEqual(TEXT("the group's MaxLODSize caps it"), McpShipReadiness::CookedSide(*Texture, Settings), 1024);
    World.MaxLODSize = 16384;
    World.LODBias = 1;
    TestEqual(TEXT("the group's LOD bias strips a mip"), McpShipReadiness::CookedSide(*Texture, Settings), 2048);
    Texture->LODBias = 1;
    TestEqual(TEXT("the texture's own bias adds to the group's"), McpShipReadiness::CookedSide(*Texture, Settings), 1024);
    Texture->MaxTextureSize = 2048;
    TestEqual(TEXT("biases strip from the size its maximum holds it to"), McpShipReadiness::CookedSide(*Texture, Settings), 512);
    Texture->MipGenSettings = TMGS_NoMipmaps;
    TestEqual(TEXT("a texture with no mips keeps its top mip"), McpShipReadiness::CookedSide(*Texture, Settings), 2048);
    Texture->MarkAsGarbage();
    Settings->MarkAsGarbage();
    return true;
}
#endif
