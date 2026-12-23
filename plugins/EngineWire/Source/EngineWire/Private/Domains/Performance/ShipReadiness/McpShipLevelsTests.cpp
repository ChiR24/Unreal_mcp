// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Performance/ShipReadiness/McpShipReadiness.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetRegistryModule.h"
#include "Domains/LevelStructure/McpLevelStructureActions.h"
#include "Engine/World.h"
#include "Internationalization/StringTable.h"
#include "Internationalization/StringTableCore.h"
#include "Misc/AutomationTest.h"
#include "Safety/McpSafeOperations.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/Package.h"

namespace McpShipLevelsTestParts
{
// The bytes of a file that holds Texts, each as Unreal saves one, among other numbers.
TArray<uint8> Saved(std::initializer_list<const TCHAR*> Texts)
{
    TArray<uint8> Bytes;
    FMemoryWriter Writer(Bytes);
    int32 Other = 7;
    for (const TCHAR* Each : Texts)
    {
        FString Text(Each);
        Writer << Other << Text;
    }
    return Bytes;
}

bool Names(const TCHAR* Level, std::initializer_list<const TCHAR*> Texts)
{
    TSet<FName> Found;
    McpShipReadiness::FLevelTexts({FName(Level)}).Find(Saved(Texts), Found);
    return Found.Num() == 1;
}
} // namespace McpShipLevelsTestParts

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpShipLevelsTest, "EngineWire.Performance.ShipReadinessLevels",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpShipLevelsTest::RunTest(const FString&)
{
    using namespace McpShipLevelsTestParts;
    const TCHAR* Stage = TEXT("/Game/Maps/L_Stage05");
    TestTrue(TEXT("a file that holds its name"), Names(Stage, {TEXT("Delay"), TEXT("L_Stage05"), TEXT("Then")}));
    TestTrue(TEXT("in any case"), Names(Stage, {TEXT("l_stage05")}));
    TestTrue(TEXT("or its path"), Names(Stage, {TEXT("/Game/Maps/L_Stage05.L_Stage05")}));
    TestTrue(TEXT("or the part a graph puts the number behind"), Names(Stage, {TEXT("L_Stage0")}));
    TestFalse(TEXT("another level's name is not its own"), Names(Stage, {TEXT("L_Stage04"), TEXT("L_Stage05_Old"), TEXT("the L_Stage05")}));
    TestTrue(TEXT("a name of other letters"), Names(TEXT("/Game/Maps/\u95A2_05"), {TEXT("\u95A2_05")}));
    TestFalse(TEXT("a plain word is a name only"), Names(TEXT("/Game/Maps/Arena"), {TEXT("Arena")}));
    TestTrue(TEXT("where levels are opened"), Names(TEXT("/Game/Maps/Arena"), {TEXT("OpenLevel"), TEXT("Arena")}));
    TestFalse(TEXT("and so is the word before a number"), Names(TEXT("/Game/Maps/Level2"), {TEXT("OpenLevel"), TEXT("Level")}));

    // Two levels and two tables on disk: a package that takes the first table names one level in it and leaves it out. The
    // other table is in no package, so what it names is nothing the game goes to.
    const FString Folder = FString::Printf(TEXT("/Game/_McpScratch/Ship%s"), *FGuid::NewGuid().ToString().Left(8));
    for (const TCHAR* Name : {TEXT("L_ShipProbe7"), TEXT("L_ShipProbe8")})
    {
        UPackage* Package = nullptr;
        UWorld* World = McpLevelStructure::CreateLevelWorld(Folder / Name, Name, Package);
        TestTrue(FString::Printf(TEXT("%s is saved"), Name), World && McpLevelStructure::SaveLevelWorld(World, Folder / Name));
        if (World)
        {
            McpLevelStructure::CleanupCreatedLevelWorldAfterSave(World, Package, Folder / Name);
        }
    }
    for (const TPair<const TCHAR*, const TCHAR*> Each : {TPair<const TCHAR*, const TCHAR*>(TEXT("ST_Next"), TEXT("L_ShipProbe7")), {TEXT("ST_Lonely"), TEXT("L_ShipProbe8")}})
    {
        UStringTable* Table = NewObject<UStringTable>(CreatePackage(*(Folder / Each.Key)), Each.Key, RF_Public | RF_Standalone);
#if MCP_HAS_STRING_TABLE_DEV_NOTES
        Table->GetMutableStringTable()->SetSourceString(TEXT("Next"), Each.Value, FString());
#else
        Table->GetMutableStringTable()->SetSourceString(TEXT("Next"), Each.Value);
#endif
        FAssetRegistryModule::AssetCreated(Table);
        TestTrue(FString::Printf(TEXT("%s is saved"), Each.Key), McpSafeAssetSave(Table));
    }
    const auto LeftOutOf = [&Folder](const TArray<FString>& Maps, const TCHAR* Level) {
        return McpShipReadiness::LevelsLeftOut(Maps).FindByPredicate([&](const McpShipReadiness::FLevelLeftOut& Each) { return Each.Level == Folder / Level; }) != nullptr;
    };
    TestTrue(TEXT("a level named in a package and not in it is left out"), LeftOutOf({Folder / TEXT("ST_Next")}, TEXT("L_ShipProbe7")));
    TestFalse(TEXT("one named only outside the package is not told"), LeftOutOf({Folder / TEXT("ST_Next")}, TEXT("L_ShipProbe8")));
    TestFalse(TEXT("nor one the package takes"), LeftOutOf({Folder / TEXT("ST_Next"), Folder / TEXT("L_ShipProbe7")}, TEXT("L_ShipProbe7")));
    const FString Told = McpShipReadiness::Describe({Folder / TEXT("L_ShipProbe7"), {Folder / TEXT("ST_Next")}});
    TestTrue(TEXT("the sentence names both, and the list to add it to"), Told.Contains(TEXT("L_ShipProbe7")) && Told.Contains(TEXT("ST_Next")) && Told.Contains(TEXT("MapsToCook")));
    TestTrue(TEXT("the probes are deleted"), McpSafeOperations::McpSafeDeleteFolder(Folder));
    return true;
}
#endif
