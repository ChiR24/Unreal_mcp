#include "Domains/MaterialAuthoring/Properties/McpMatUsage.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/MorphTarget.h"
#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Engine/SkeletalMesh.h"
#if __has_include("Engine/SkinnedAssetCommon.h") // FSkeletalMaterial on 5.1+; SkeletalMesh.h includes it only from 5.5
#include "Engine/SkinnedAssetCommon.h"
#endif
#include "Foundation/McpCapabilityPrincipal.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMaterialUsagePaletteTest, "EngineWire.MaterialAuthoring.UsageOfAPalette",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Nineteen colours of one material were each given the Nanite usage, and from UE 5.8 each then compiled shaders of its own. The material
// takes it for all of them, unless many with shaders of their own would have to compile them again.
bool FMcpMaterialUsagePaletteTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UPackage* Package = CreatePackage(TEXT("/Game/McpUsageTest_Palette/M_Paint"));
    Package->SetFlags(RF_Transient);
    UMaterial* Paint = NewObject<UMaterial>(Package, TEXT("M_Paint"), RF_Public | RF_Transient);
    TArray<UMaterialInstanceConstant*> Colours;
    for (const TCHAR* Name : {TEXT("MI_Red"), TEXT("MI_Blue"), TEXT("MI_Cloth")})
    {
        Colours.Add(NewObject<UMaterialInstanceConstant>(Package, Name, RF_Public | RF_Transient));
        Colours.Last()->SetParentEditorOnly(Paint);
    }
    ON_SCOPE_EXIT
    {
        for (UMaterialInstanceConstant* Colour : Colours) Colour->MarkAsGarbage();
        Paint->MarkAsGarbage();
        Package->SetDirtyFlag(false);
        Package->MarkAsGarbage();
    };
    TArray<UMaterialInterface*> Given = {Colours[0], Colours[1]};
    const McpMaterialUsage::FEnsured Ensured = McpMaterialUsage::Ensure(Given, MATUSAGE_Nanite);
    TestTrue(TEXT("the material takes the flag for its colours"), Ensured.Set.Num() == 1 && Ensured.Set[0] == Paint && Ensured.Missing.Num() == 0);
    TestTrue(TEXT("each of them has it"), McpMaterialUsage::UsageNames(Colours[0]).Contains(TEXT("Nanite")) && McpMaterialUsage::UsageNames(Colours[1]).Contains(TEXT("Nanite")));
    TestFalse(TEXT("and none has shaders of its own for it"), Colours[0]->bHasStaticPermutationResource || Colours[1]->bHasStaticPermutationResource);

    Colours[2]->BasePropertyOverrides.bOverride_TwoSided = true;
    Colours[2]->BasePropertyOverrides.TwoSided = true;
    Colours[2]->UpdateStaticPermutation();
    TestTrue(TEXT("a two-sided one has"), Colours[2]->bHasStaticPermutationResource);
    UMaterialInterface* const Red = Colours[0];
    TestTrue(TEXT("beside that one the material takes a colour's next flag too"), McpMaterialUsage::FlagOwner(Red, MATUSAGE_SkeletalMesh) == Paint);
    for (int32 At = 0; At < 8; ++At)
    {
        Colours.Add(NewObject<UMaterialInstanceConstant>(Package, NAME_None, RF_Public | RF_Transient));
        Colours.Last()->SetParentEditorOnly(Paint);
        Colours.Last()->bHasStaticPermutationResource = true; // as an override gives it; never drawn, so nothing is compiled for it here
    }
#if MCP_HAS_MATERIAL_INSTANCE_USAGE_FLAGS
    TestTrue(TEXT("beside nine the colour takes it by itself"), McpMaterialUsage::FlagOwner(Red, MATUSAGE_SkeletalMesh) == Red);
#else
    TestTrue(TEXT("before UE 5.8 the material holds every flag"), McpMaterialUsage::FlagOwner(Red, MATUSAGE_SkeletalMesh) == Paint);
#endif
    TestTrue(TEXT("and the one it has is the material's"), McpMaterialUsage::FlagOwner(Red, MATUSAGE_Nanite) == Paint);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMaterialUsageMorphTest, "EngineWire.MaterialAuthoring.MorphUsage",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// While a morph target plays, a material in a slot it moves needs the MorphTargets usage. Six face materials of a game lacked it:
// a packaged game would have drawn them as the default material, and validate_assets answered that nothing was missing.
bool FMcpMaterialUsageMorphTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const USkeletalMesh* Cube = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
    if (!TestNotNull(TEXT("the engine's skeletal cube"), Cube))
    {
        return false;
    }
    UPackage* Package = CreatePackage(TEXT("/Game/McpUsageTest_Morph/SK_Face"));
    Package->SetFlags(RF_Transient);
    USkeletalMesh* Mesh = DuplicateObject<USkeletalMesh>(Cube, Package, TEXT("SK_Face"));
    UMaterial* Material = NewObject<UMaterial>(Package, TEXT("M_Face"), RF_Public | RF_Transient);
    ON_SCOPE_EXIT
    {
        Material->MarkAsGarbage();
        Mesh->MarkAsGarbage();
        Package->SetDirtyFlag(false);
        Package->MarkAsGarbage();
    };
    Mesh->GetMaterials()[0].MaterialInterface = Material;
    const auto Missing = [Mesh](const TCHAR* Usage)
    {
        return McpSystemControlHandlers::McpMissingMaterialUsage(Mesh).ContainsByPredicate([Usage](const TSharedPtr<FJsonValue>& Row)
            { return Row->AsObject()->GetStringField(TEXT("usage")) == Usage && !Row->AsObject()->HasField(TEXT("unsaved")); });
    };
    TestEqual(TEXT("a mesh with no morph target has no slot one moves"), McpMaterialUsage::MorphSlots(Mesh).Num(), 0);
    TestTrue(TEXT("its material lacks the skeletal usage"), Missing(TEXT("SkeletalMesh")));
    TestFalse(TEXT("and needs no morph target usage"), Missing(TEXT("MorphTargets")));

    UMorphTarget* Smile = NewObject<UMorphTarget>(Mesh, TEXT("Smile"));
    Smile->GetMorphLODModels().AddDefaulted_GetRef().SectionIndices.Add(0);
    Mesh->GetMorphTargets().Add(Smile);
    TestTrue(TEXT("with one, the slot of the section it moves is found"), McpMaterialUsage::MorphSlots(Mesh).Contains(0));
    TestTrue(TEXT("and its material lacks the morph target usage"), Missing(TEXT("MorphTargets")));

    FJsonObject Reply;
    TestEqual(TEXT("a tool that gives a mesh morph targets leaves none without it"), McpMaterialUsage::EnsureForMorphSlots(Mesh, false, Reply), 0);
    TestTrue(TEXT("it says which it set"), Reply.HasField(TEXT("materialUsageSet")));
    TestTrue(TEXT("the material's usages list it"), McpMaterialUsage::UsageNames(Material).Contains(TEXT("MorphTargets")));
    TestFalse(TEXT("and nothing it was not given"), McpMaterialUsage::UsageNames(Material).Contains(TEXT("Nanite")));
    return true;
}
#endif
