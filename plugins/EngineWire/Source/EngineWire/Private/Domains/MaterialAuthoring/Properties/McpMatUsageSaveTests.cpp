#include "Domains/MaterialAuthoring/Properties/McpMatUsage.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMaterialUsageSavesPendingTest, "EngineWire.MaterialAuthoring.UsageSavesPending",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The engine sets a missing usage flag while a mesh that draws the material loads, and cannot mark the package dirty
// then: the flag waits in memory on a clean package. A save that passes over clean packages left it there while the
// reply named the material as set and saved. The ensure's save marks the package first, so the asset file gets the flag.
bool FMcpMaterialUsageSavesPendingTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Name = TEXT("/Game/McpUsageTest_Pending/M_Pending_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
    UPackage* Package = CreatePackage(*Name);
    UMaterial* Material = NewObject<UMaterial>(Package, *FPackageName::GetShortName(Name), RF_Public | RF_Standalone);
    const FString File = FPackageName::LongPackageNameToFilename(Name, FPackageName::GetAssetPackageExtension());
    ON_SCOPE_EXIT
    {
        Material->ClearFlags(RF_Public | RF_Standalone);
        Material->MarkAsGarbage();
        Package->SetDirtyFlag(false);
        Package->MarkAsGarbage();
        IFileManager::Get().Delete(*File, false, true, true);
    };
    TestTrue(TEXT("the material is saved without the flag"), McpSafeOperations::McpSafeAssetSave(Material) && IFileManager::Get().FileExists(*File));
    const FDateTime Saved = IFileManager::Get().GetTimeStamp(*File);
    // As the engine leaves it while a mesh loads: the flag set, the package not marked.
#if MCP_HAS_MATERIAL_INSTANCE_USAGE_FLAGS
    Material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
#else
    // Before 5.8 the engine's setter is private: the flag is set through its property.
    FindFProperty<FBoolProperty>(UMaterial::StaticClass(), TEXT("bUsedWithInstancedStaticMeshes"))->SetPropertyValue_InContainer(Material, true);
#endif
    Package->SetDirtyFlag(false);
    TestTrue(TEXT("the flag waits for a save"), McpMaterialUsage::Pending(Material, MATUSAGE_InstancedStaticMeshes));

    FPlatformProcess::Sleep(1.1f);  // a file time can have a one-second grain
    FJsonObject Out;
    UMaterialInterface* Given = Material;
    TestEqual(TEXT("nothing is left without the flag"),
              McpMaterialUsage::EnsureForMaterials(MakeArrayView(&Given, 1), MATUSAGE_InstancedStaticMeshes, true, Out), 0);
    const TArray<TSharedPtr<FJsonValue>>* Set = nullptr;
    TestTrue(TEXT("the reply names it as set and saved"), Out.TryGetArrayField(TEXT("materialUsageSet"), Set) && Set->Num() == 1);
    TestTrue(TEXT("its asset file is written again"), IFileManager::Get().GetTimeStamp(*File) > Saved);
    TestFalse(TEXT("the flag no longer waits for a save"), McpMaterialUsage::Pending(Material, MATUSAGE_InstancedStaticMeshes));
    return true;
}
#endif
