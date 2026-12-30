// McpTextureSaveStreamingTests.cpp — a save settles texture streaming only for a package that holds a texture, and the
// settle leaves the streamer able to run its next update.

#include "Safety/McpSafeOperationsAssetSave.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"
#include "Engine/Texture2D.h"
#include "Foundation/BridgeHelpers/Assets/McpTextureBuilds.h"
#include "HAL/PlatformProcess.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Testing/McpIsolatedTest.h"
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

	TestTrue(TEXT("a package holding a texture is settled before its save"), McpTexturesOf(TexturePackage).Num() == 1);
	TestTrue(TEXT("a package holding a material is not"), McpTexturesOf(MaterialPackage).Num() == 0);
	TestTrue(TEXT("an empty package is not"), McpTexturesOf(EmptyPackage).Num() == 0);

	// The settle runs a full update; the streamer's next update and a texture's own streaming wait follow it.
	McpSettleTexturesBeforeSave(TexturePackage);
	McpSettleTexturesBeforeSave(MaterialPackage);
	McpSettleTexturesBeforeSave(nullptr);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpTextureSaveBusyTest, "EngineWire.Safety.TextureSaveBusy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A picture changed and saved while no worker is free to build it, as on a machine with much to do. From UE 5.8 on the
// engine's save cancels a build that has not begun, and the picture kept its stand-in. Only an editor that draws has one.
bool FMcpTextureSaveBusyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!McpRequireIsolatedTest(*this)) return false;
	FMcpDaily Daily(*this);
	Daily.Run(TEXT(R"((asset.duplicate :sourcePath "/Engine/EngineResources/GradientTexture0" :destinationPath "/Game/DAILY/T_DAILY"))"));
	const UTexture2D* const Picture = Daily.Asset<UTexture2D>(TEXT("T_"));
	if (Daily.bOff || !TestNotNull(TEXT("a picture"), Picture))
	{
		return Daily.bOff;
	}
	McpFinishTextureBuilds(TArray<const UTexture*>{Picture});
	FQueuedThreadPool& Workers = *FTextureCompilingManager::Get().GetThreadPool();
	for (int32 At = 0; At < 2 * Workers.GetNumThreads(); ++At)
	{
		AsyncPool(Workers, [] { FPlatformProcess::Sleep(0.2f); });
	}
	const FString Said = Daily.Run(TEXT(R"((let set (texture.configure_texture :setting "compression" :assetPath "/Game/DAILY/T_DAILY" :compressionSettings "Masks"))
(return (list set.compressionSettings set.saved)))"));
	TestEqual(TEXT("it is changed and saved"), Said, FString(TEXT("TC_Masks 1")));
	return TestFalse(TEXT("and it is itself, no stand-in"), Picture->IsDefaultTexture());
}

#endif // WITH_DEV_AUTOMATION_TESTS
