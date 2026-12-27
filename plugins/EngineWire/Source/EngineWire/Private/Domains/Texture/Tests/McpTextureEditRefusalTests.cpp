#include "Domains/Texture/McpTextureShared.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Texture2D.h"
#include "Foundation/BridgeHelpers/Assets/McpTextureBuilds.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpTextureEditRefusalTest, "EngineWire.Texture.EditRefusals",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// These edits rewrite the pixels in place and save them, so a value that means something else is refused with no pixel
// touched: an unknown channel was read as RGB, and levels told from 0 to 255 turned the whole texture black.
bool FMcpTextureEditRefusalTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpTextureHandlers;
    const FString Path = TEXT("/Temp/McpTextureEdit_") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("/T_Swatch");
    UPackage* Package = CreatePackage(*Path);
    UTexture2D* Swatch = NewObject<UTexture2D>(Package, TEXT("T_Swatch"), RF_Public | RF_Standalone);
    ON_SCOPE_EXIT
    {
        Swatch->ClearFlags(RF_Standalone);
        Package->SetDirtyFlag(false);
        Package->MarkAsGarbage();
    };
    const TArray<uint8> Pixels = {10, 60, 200, 255, 90, 120, 30, 128, 0, 255, 77, 0, 180, 40, 220, 64}; // 2 x 2, B G R A
    Swatch->Source.Init(2, 2, 1, 1, TSF_BGRA8, Pixels.GetData());
    const auto Now = [Swatch] { return ReadSourceBGRA(Swatch); };
    const auto Ask = [&Path](const TCHAR* Action, const TCHAR* Values)
    {
        TSharedPtr<FJsonObject> Params;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Values)), Params);
        Params->SetStringField(TEXT("assetPath"), Path);
        Params->SetBoolField(TEXT("save"), false);
        const bool bCurves = FCString::Strcmp(Action, TEXT("adjust_curves")) == 0;
        const TSharedPtr<FJsonObject> Reply = bCurves ? HandleAdjustCurves(Params) : HandleTextureColorAction(Action, Params);
        return Reply.IsValid() && Reply->GetBoolField(TEXT("success"));
    };

    TestFalse(TEXT("an unknown channel is refused"), Ask(TEXT("invert"), TEXT(R"({"channel": "RG"})")));
    TestFalse(TEXT("levels from 0 to 255 are refused"), Ask(TEXT("adjust_levels"), TEXT(R"({"inBlack": 16, "inWhite": 235})")));
    TestFalse(TEXT("and a white point under the black one"), Ask(TEXT("adjust_levels"), TEXT(R"({"inBlack": 0.8, "inWhite": 0.2})")));
    TestFalse(TEXT("a curve from 0 to 255 is refused"),
              Ask(TEXT("adjust_curves"), TEXT(R"({"curvePoints": [{"x": 0, "y": 0}, {"x": 255, "y": 255}]})")));
    TestFalse(TEXT("and a curve for an unknown channel"),
              Ask(TEXT("adjust_curves"), TEXT(R"({"channel": "Luma", "curvePoints": [{"x": 0, "y": 0}, {"x": 1, "y": 0.5}]})")));
    const auto Alias = MakeShared<FJsonObject>();
    for (const TCHAR* Field : {TEXT("outputPath"), TEXT("baseTexture"), TEXT("blendTexture"), TEXT("sourcePath"), TEXT("sourceTexture"), TEXT("redTexture")}) Alias->SetStringField(Field, Path);
    TestFalse(TEXT("combine refuses alias"), HandleCombineTextures(Alias)->GetBoolField(TEXT("success")));
    TestFalse(TEXT("resize refuses alias"), HandleResizeTexture(Alias)->GetBoolField(TEXT("success")));
    TestFalse(TEXT("normal refuses alias"), HandleCreateNormalFromHeight(Alias)->GetBoolField(TEXT("success")));
    TestFalse(TEXT("pack refuses alias"), HandleChannelPack(Alias)->GetBoolField(TEXT("success")));
    TestTrue(TEXT("no pixel changed"), Now() == Pixels);

    TestTrue(TEXT("one channel is taken by its word"), Ask(TEXT("invert"), TEXT(R"({"channel": "alpha"})")));
    TArray<uint8> Expected = Pixels;
    for (int32 Index = 3; Index < Expected.Num(); Index += 4) { Expected[Index] = 255 - Expected[Index]; }
    TestTrue(TEXT("and it alone changes"), Now() == Expected);
    TestTrue(TEXT("RGBA is all four"), Ask(TEXT("invert"), TEXT(R"({"channel": "RGBA"})")));
    for (uint8& Value : Expected) { Value = 255 - Value; }
    TestTrue(TEXT("every byte turned"), Now() == Expected);
    McpFinishTextureBuilds({Swatch});
    const uint8 Mips[] = {0,1,2,3,99};
    Swatch->Source.Init(2, 2, 1, 2, TSF_G8, Mips);
    FString Loaded, Why;
    TestNull(TEXT("authored mip chain is not converted"), LoadSourceTexture(Path, TEXT("assetPath"), Loaded, Why, true, nullptr));
    TestTrue(TEXT("source layout survives"), Swatch->Source.GetFormat() == TSF_G8 && Swatch->Source.GetNumMips() == 2);
    const uint8* Last = Swatch->Source.LockMipReadOnly(1);
    TestTrue(TEXT("second mip survives"), Last && *Last == 99);
    if (Last) Swatch->Source.UnlockMip(1);
    return true;
}
#endif
