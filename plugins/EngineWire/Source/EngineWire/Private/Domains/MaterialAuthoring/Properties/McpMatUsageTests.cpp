#include "Domains/MaterialAuthoring/Properties/McpMatUsage.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/McpCapabilityPrincipal.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMaterialUsageCallerPathsTest, "EngineWire.MaterialAuthoring.UsageCallerPaths",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A caller held to its own folder reaches another team's material with no path the gate checks (a Set Material pin's
// default, a source mesh's slot): its usage flag is left as it is and named, where it was set in memory, its save then
// refused, and the reply still said it was set. The team whose folder it is gets it set.
bool FMcpMaterialUsageCallerPathsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UPackage* Theirs = CreatePackage(TEXT("/Game/McpUsageTest_TeamB/M_TheirSkin"));
    Theirs->SetFlags(RF_Transient);
    UMaterial* Material = NewObject<UMaterial>(Theirs, TEXT("M_TheirSkin"), RF_Public | RF_Transient);
    ON_SCOPE_EXIT
    {
        Material->MarkAsGarbage();
        Theirs->SetDirtyFlag(false);  // never saved: the flag set below only marked it
        Theirs->MarkAsGarbage();
    };
    UMaterialInterface* Given = Material;
    TestFalse(TEXT("a new material has no skeletal usage"), Material->GetUsageByFlag(MATUSAGE_SkeletalMesh));

    FMcpCapabilityPrincipal TeamA;
    TeamA.Identity = TEXT("scoped:teama");
    TeamA.Scopes = {EMcpCapabilityScope::Read, EMcpCapabilityScope::Write};
    TeamA.AllowedPathPrefixes = {TEXT("/Game/McpUsageTest_TeamA")};
    {
        const McpCapabilityPrincipal::FActiveRequestScope Caller(&TeamA);
        const McpMaterialUsage::FEnsured Ensured = McpMaterialUsage::Ensure(MakeArrayView(&Given, 1), MATUSAGE_SkeletalMesh);
        TestEqual(TEXT("another team's material is not set"), Ensured.Set.Num(), 0);
        TestTrue(TEXT("it is named, saying why"),
                 Ensured.Missing.Num() == 1 && Ensured.Missing[0].Contains(TEXT("M_TheirSkin")) &&
                     Ensured.Missing[0].Contains(TEXT("outside the paths this caller may change")));
        TestFalse(TEXT("its flag is not changed, even in memory"), Material->GetUsageByFlag(MATUSAGE_SkeletalMesh));
    }

    FMcpCapabilityPrincipal TeamB = TeamA;
    TeamB.Identity = TEXT("scoped:teamb");
    TeamB.AllowedPathPrefixes = {TEXT("/Game/McpUsageTest_TeamB")};
    {
        const McpCapabilityPrincipal::FActiveRequestScope Caller(&TeamB);
        const McpMaterialUsage::FEnsured Ensured = McpMaterialUsage::Ensure(MakeArrayView(&Given, 1), MATUSAGE_SkeletalMesh);
        TestTrue(TEXT("the team whose folder it is gets it set"), Ensured.Set.Num() == 1 && Ensured.Set[0] == Material);
        TestEqual(TEXT("with nothing missing"), Ensured.Missing.Num(), 0);
        TestTrue(TEXT("the flag is set"), Material->GetUsageByFlag(MATUSAGE_SkeletalMesh));
    }
    return true;
}
#endif
