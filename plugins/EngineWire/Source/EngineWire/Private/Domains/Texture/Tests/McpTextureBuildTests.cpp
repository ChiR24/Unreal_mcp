// McpTextureBuildTests.cpp — get_texture_info and the texture description answer a texture still being built with its
// own size, format and mips, not the engine stand-in's.

#include "Domains/Inspect/McpInspectShared.h"
#include "Domains/Texture/McpTextureShared.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

namespace
{
// A texture asset in memory, given a 64x48 source and built again as an edit does it: in the background, as an editor
// builds a texture it has just loaded.
UTexture2D* BuildingProbe(const FString& Name)
{
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Game/MCPTest/%s"), *Name));
    Package->SetFlags(RF_Transient);
    UTexture2D* Texture = NewObject<UTexture2D>(Package, *Name, RF_Public | RF_Transient);
    TArray<uint8> Pixels;
    Pixels.Init(128, 64 * 48 * 4);
    Texture->Source.Init(64, 48, 1, 1, TSF_BGRA8, Pixels.GetData());
    Texture->PostEditChange();
    return Texture;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpTextureReadWhileBuildingTest,
    "EngineWire.Texture.ReadWhileBuilding",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpTextureReadWhileBuildingTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!FApp::CanEverRender())
    {
        // An editor that draws nothing (-nullrhi) builds no texture at all, so none is ever being built to be read.
        AddInfo(TEXT("This editor draws nothing, so it builds no texture: there is no texture being built to read."));
        return true;
    }
    IConsoleVariable* Async = IConsoleManager::Get().FindConsoleVariable(TEXT("Editor.AsyncTextureCompilation"));
    if (!TestNotNull(TEXT("the editor builds textures in the background when asked"), Async))
    {
        return false;
    }
    const FString Was = Async->GetString();
    Async->Set(TEXT("1"), ECVF_SetByCode);

    const FString Name = FString::Printf(TEXT("TextureBuildProbe_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
    UTexture2D* Info = BuildingProbe(Name);
    UTexture2D* Described = BuildingProbe(Name + TEXT("_B"));
    TestTrue(TEXT("both probes are still being built when they are read"), Info->IsDefaultTexture() && Described->IsDefaultTexture());

    const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
    Params->SetStringField(TEXT("assetPath"), FString::Printf(TEXT("/Game/MCPTest/%s"), *Name));
    const TSharedPtr<FJsonObject> Reply = McpTextureHandlers::HandleTextureInfoAction(Params);
    const TSharedPtr<FJsonObject>* Read = nullptr;
    if (TestTrue(TEXT("get_texture_info answers"), Reply->GetBoolField(TEXT("success")) && Reply->TryGetObjectField(TEXT("textureInfo"), Read)))
    {
        TestEqual(TEXT("get_texture_info reads the texture's own width"), int32((*Read)->GetNumberField(TEXT("width"))), 64);
        TestEqual(TEXT("and its own height"), int32((*Read)->GetNumberField(TEXT("height"))), 48);
        TestEqual(TEXT("and its own pixel format"), (*Read)->GetStringField(TEXT("format")), FString(GPixelFormats[Info->GetPlatformData()->PixelFormat].Name));
    }

    const TSharedPtr<FJsonObject> Description = MakeShared<FJsonObject>();
    McpInspectHandlers::McpDescribeTextureAsset(Described, Description);
    TestEqual(TEXT("the texture description reads its own width"), int32(Description->GetNumberField(TEXT("width"))), 64);
    TestEqual(TEXT("and its own height"), int32(Description->GetNumberField(TEXT("sizeY"))), 48);
    TestEqual(TEXT("and its own mips"), int32(Description->GetNumberField(TEXT("mipCount"))), Described->GetPlatformData()->Mips.Num());

    Async->Set(*Was, ECVF_SetByCode);
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
