// McpTextureSaveStreamingTests.cpp — a save settles texture streaming only for a package that holds a texture, and the
// settle leaves the streamer able to run its next update.

#include "Safety/McpSafeOperationsAssetSave.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpTextureSaveStreamingTest,
	"EngineWire.Safety.TextureSaveStreaming",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpTextureSaveStreamingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpSafeOperations;
	// Packages that never reach disk.
	UPackage* TexturePackage = CreatePackage(TEXT("/Game/McpTextureSaveStreamingTest/T_Settle"));
	UTexture2D* Texture = UTexture2D::CreateTransient(64, 64);
	Texture->Rename(TEXT("T_Settle"), TexturePackage, REN_DontCreateRedirectors | REN_NonTransactional);
	UPackage* MaterialPackage = CreatePackage(TEXT("/Game/McpTextureSaveStreamingTest/M_Settle"));
	UMaterial* Material = NewObject<UMaterial>(MaterialPackage, TEXT("M_Settle"), RF_Transient);
	UPackage* EmptyPackage = CreatePackage(TEXT("/Game/McpTextureSaveStreamingTest/Empty"));

	TestTrue(TEXT("a package holding a texture is settled before its save"), McpPackageHoldsTexture(TexturePackage));
	TestFalse(TEXT("a package holding a material is not"), McpPackageHoldsTexture(MaterialPackage));
	TestFalse(TEXT("an empty package is not"), McpPackageHoldsTexture(EmptyPackage));

	// The settle runs a full update; the streamer's next update and a texture's own streaming wait follow it.
	McpSettleTextureStreamingBeforeSave(TexturePackage);
	McpSettleTextureStreamingBeforeSave(MaterialPackage);
	McpSettleTextureStreamingBeforeSave(nullptr);
	if (!IStreamingManager::HasShutdown())
	{
		IStreamingManager::Get().UpdateResourceStreaming(0.0f);
	}
	Texture->WaitForStreaming();

	Texture->MarkAsGarbage();
	Material->MarkAsGarbage();
	TexturePackage->MarkAsGarbage();
	MaterialPackage->MarkAsGarbage();
	EmptyPackage->MarkAsGarbage();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
