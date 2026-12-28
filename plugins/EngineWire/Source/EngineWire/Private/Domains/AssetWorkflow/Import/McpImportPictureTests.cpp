// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Testing/McpIsolatedTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpImportPictureTest, "EngineWire.AssetWorkflow.ImportPicture", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A mask comes in as one. That took a second call for each picture, and one left as the colour it is taken for is bent by its sRGB.
bool FMcpImportPictureTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    TArray<FColor> Pixels;
    for (int32 At = 0; At < 64; ++At) Pixels.Add(FColor(4 * At, 255 - 4 * At, 128));
    TArray64<uint8> Png;
    FImageUtils::PNGCompressImageArray(8, 8, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
    const FString File = FPaths::ProjectSavedDir() / TEXT("T_") + Daily->Name + TEXT(".png");
    TestTrue(TEXT("the picture is written"), FFileHelper::SaveArrayToFile(Png, *File));
    Daily->Start(TEXT(R"((let mask (asset.import :sourcePath "Saved/T_DAILY.png" :destinationPath "/Game/DAILY/T_DAILY.T_DAILY" :compressionSettings "Masks"))
(let plain (asset.import :sourcePath "Saved/T_DAILY.png" :destinationPath "/Game/DAILY/Sub/T_DAILY"))
(return (list mask.compressionSettings mask.saved plain.assetPath (try (asset.import :sourcePath "Saved/T_DAILY.png" :destinationPath "/Game/DAILY/T_Other.T_Other" :compressionSettings "Maskes") "refused"))))"));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, File, From = FPlatformTime::Seconds()]() -> bool
    {
        if (!Daily->IsDone() && FPlatformTime::Seconds() < From + 60.0)
        {
            return false;
        }
        TestTrue(TEXT("the import answers"), Daily->IsDone());
        const FString Said = Daily->Finish();
        IFileManager::Get().Delete(*File, false, true, true);
        const UTexture2D* const Mask = Daily->Asset<UTexture2D>(TEXT("T_"));
        TestTrue(TEXT("it is a mask, without sRGB, and saved as one; its name behind a folder is no folder; a word that is no setting is refused: ") + Said,
                 Daily->bOff || (Said == FString::Printf(TEXT("TC_Masks 1 /Game/%s/Sub/T_%s refused"), *Daily->Name, *Daily->Name) && Mask && Mask->CompressionSettings == TC_Masks && !Mask->SRGB && !Mask->GetOutermost()->IsDirty()));
        return true;
    }));
    return true;
}
#endif
