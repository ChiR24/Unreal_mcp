// McpDailyDeletesTests.cpp — assets deleted together, without force: what uses another goes before it, and two that use each
// other go at once. Each was kept as "referenced by" the other, in a list as in a folder.

#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/BridgeHelpers/Assets/McpAssetReferencers.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDeleteRoundsTest, "EngineWire.AssetWorkflow.DeleteRounds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyDeletesTest, "EngineWire.Daily.Deletes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDeleteRoundsTest::RunTest(const FString& Parameters)
{
    const auto Rounds = [](const TArray<TArray<int32>>& Users)
    {
        return FString::JoinBy(McpDeleteRounds(Users), TEXT(" "), [](int32 Round) { return FString::FromInt(Round); });
    };
    TestEqual(TEXT("a material, its mesh, the Blueprint with it: from the last to the first"), Rounds({{1}, {2}, {}}), FString(TEXT("2 1 0")));
    TestEqual(TEXT("two that use each other share a round, what one of them uses comes after"), Rounds({{1}, {0}, {0}}), FString(TEXT("0 0 1")));
    TestEqual(TEXT("and both come after what uses one of them"), Rounds({{1, 2}, {0}, {}}), FString(TEXT("1 1 0")));
    TestEqual(TEXT("strangers go together"), Rounds({{1}, {0}, {3}, {2}, {}}), FString(TEXT("0 0 0 0 0")));
    return true;
}

bool FMcpDailyDeletesTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    for (const TCHAR* Paths : {TEXT("\"/Game/DAILY/BP_DAILY\" \"/Game/DAILY/BP_DAILYb\""), TEXT("\"/Game/DAILY\"")})
    {
        const FString Deleted = Daily.Run(*FString::Printf(TEXT(R"ew(
(blueprint.create :name "BP_DAILY" :savePath "/Game/DAILY" :parentClass "Actor")
(blueprint.create :name "BP_DAILYb" :savePath "/Game/DAILY" :parentClass "Actor")
(blueprint.edit_variable :edit "add_variable" :blueprintPath "/Game/DAILY/BP_DAILY" :variableName "Other" :variableType "/Game/DAILY/BP_DAILYb")
(blueprint.edit_variable :edit "add_variable" :blueprintPath "/Game/DAILY/BP_DAILYb" :variableName "Other" :variableType "/Game/DAILY/BP_DAILY")
(let one (blueprint.compile :blueprintPath "/Game/DAILY/BP_DAILY" :saveAfterCompile true))
(let two (blueprint.compile :blueprintPath "/Game/DAILY/BP_DAILYb" :saveAfterCompile true))
(let gone (asset.delete :paths (list %s)))
(return (list one.compiled two.compiled gone.deletedCount))
)ew"), Paths), {TEXT("asset.delete")});
        if (Daily.bOff)
        {
            return true;
        }
        TestEqual(FString::Printf(TEXT("both compile and both go (%s)"), Paths), Deleted, FString(TEXT("1 1 2")));
        TestFalse(TEXT("and no file of them is left"), FPackageName::DoesPackageExist(FString::Printf(TEXT("/Game/%s/BP_%s"), *Daily.Name, *Daily.Name))
            || FPackageName::DoesPackageExist(FString::Printf(TEXT("/Game/%s/BP_%sb"), *Daily.Name, *Daily.Name)));
    }
    return true;
}
#endif
