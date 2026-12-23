// Copyright (c) 2025 EngineWire Contributors

#include "Domains/MaterialAuthoring/McpMatPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMatBatchSavesOnceTest, "EngineWire.MaterialAuthoring.BatchSavesOnce",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A property step of build_material_graph saved the material before the batch had recompiled it. The save draws a
// thumbnail, which asked for a shader of the new blend mode while the material held those of the old one, and the engine
// stopped the editor. The step leaves the save to the batch; a call of its own recompiles and saves.
bool FMcpMatBatchSavesOnceTest::RunTest(const FString& Parameters)
{
  (void)Parameters;
  const FString Name = TEXT("/Game/McpBatchSaveTest/M_Batch_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
  UPackage* Package = CreatePackage(*Name);
  UMaterial* Material = NewObject<UMaterial>(Package, *FPackageName::GetShortName(Name), RF_Public | RF_Standalone);
  const FString File = FPackageName::LongPackageNameToFilename(Name, FPackageName::GetAssetPackageExtension());
  ON_SCOPE_EXIT
  {
    Material->ClearFlags(RF_Public | RF_Standalone);
    Material->MarkAsGarbage();
    Package->SetDirtyFlag(false);
    Package->MarkAsGarbage();
    IFileManager::Get().DeleteDirectory(*FPaths::GetPath(File), false, true); // the folder is this test's own
  };
  const auto Ask = [&Name](const FString& Id, const TCHAR* Mode, bool bStep) {
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("assetPath"), Name);
    Payload->SetStringField(TEXT("blendMode"), Mode);
    return McpCaptureResponse(Id, [&] {
      McpMaterialAuthoringHandlers::HandleSetMaterialEnumProperty(GEditor->GetEditorSubsystem<UEngineWireSubsystem>(), Id,
                                                                  TEXT("set_blend_mode"), Payload, nullptr);
    }, bStep);
  };
  TestTrue(TEXT("a step sets the blend mode"), Ask(TEXT("batch-saves-once-step"), TEXT("Translucent"), true).bSuccess && Material->BlendMode == BLEND_Translucent);
  TestFalse(TEXT("and leaves the save to the batch"), IFileManager::Get().FileExists(*File));
  TestTrue(TEXT("a call of its own sets it"), Ask(TEXT("batch-saves-once-own"), TEXT("Additive"), false).bSuccess && Material->BlendMode == BLEND_Additive);
  TestTrue(TEXT("and saves"), IFileManager::Get().FileExists(*File));
  return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
