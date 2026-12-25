// McpBuiltMaterialTests.cpp — a material the plugin builds for itself: made once, made again for another version, never over the user's.
#include "Domains/McpBuiltMaterial.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "HAL/FileManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Testing/McpIsolatedTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBuiltMaterialTest, "EngineWire.Rendering.BuiltMaterial", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpBuiltMaterialTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  if (!McpRequireIsolatedTest(*this)) return false;
  const FString Folder = TEXT("/Game/McpBuilt_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
  int32 Built = 0;
  FString Why;
  TArray<UMaterial *> Made;
  ON_SCOPE_EXIT {
    for (UMaterial *Each : Made) {
      FAssetRegistryModule::AssetDeleted(Each);
      Each->GetOutermost()->SetDirtyFlag(false);
      Each->ClearFlags(RF_Public | RF_Standalone);
      Each->MarkAsGarbage();
    }
    IFileManager::Get().DeleteDirectory(*FPackageName::LongPackageNameToFilename(Folder), false, true);
  };
  const auto Get = [&](float Version, const TCHAR *Name = TEXT("M_Own"), bool bBroken = false) {
    Why.Reset();
    return McpBuiltMaterial::Get(Folder, Name, Version, [&](UMaterial &M) {
      ++Built;
      Made.AddUnique(&M);
      UMaterialExpression *Color = bBroken ? static_cast<UMaterialExpression *>(NewObject<UMaterialExpressionComponentMask>(&M)) // of nothing: no shader
                                           : NewObject<UMaterialExpressionConstant3Vector>(&M);
      UMaterialExpressionScalarParameter *Mark = NewObject<UMaterialExpressionScalarParameter>(&M);
      Mark->ParameterName = TEXT("GraphVersion");
      Mark->DefaultValue = Version;
      MCP_GET_MATERIAL_EXPRESSIONS(&M).Add(Color);
      MCP_GET_MATERIAL_EXPRESSIONS(&M).Add(Mark);
      MCP_GET_MATERIAL_INPUT(&M, EmissiveColor).Connect(0, Color);
    }, Why);
  };
  UMaterial *First = Get(1);
  if (!TestNotNull(*(TEXT("made where there was none, with or without rendering: ") + Why), First)) return false;
  TestTrue(TEXT("and saved"), Built == 1 && !First->GetOutermost()->IsDirty() && FPackageName::DoesPackageExist(Folder / TEXT("M_Own")));
  TestTrue(TEXT("taken as it is the next time"), Get(1) == First && Built == 1);
  TestTrue(TEXT("built again for another version, and saved"), Get(2) == First && Built == 2 && !First->GetOutermost()->IsDirty());
  First->MarkPackageDirty();
  TestTrue(TEXT("edits not saved are kept: ") + Why, Get(3) == nullptr && Built == 2 && Why.Contains(TEXT("unsaved changes")));
  First->GetOutermost()->SetDirtyFlag(false);
  MCP_GET_MATERIAL_EXPRESSIONS(First).Empty();
  TestTrue(TEXT("and a material without the mark is the user's"), Get(3) == nullptr && Built == 2 && Why.Contains(TEXT("of your own")));
  if (FApp::CanEverRender()) { // no shader is made without rendering, so none fails
    const TCHAR *Broken = TEXT("M_Broken");
    TestTrue(TEXT("one that does not compile is not saved: ") + Why, Get(1, Broken, true) == nullptr && Why.Contains(TEXT("did not compile")) && !FPackageName::DoesPackageExist(Folder / Broken));
    TestTrue(TEXT("and is no edit of the user's the next time: ") + Why, Get(1, Broken, true) == nullptr && Why.Contains(TEXT("did not compile")));
    TestTrue(TEXT("put right, it is saved: ") + Why, Get(2, Broken) != nullptr && FPackageName::DoesPackageExist(Folder / Broken));
  }
  return true;
}
#endif
