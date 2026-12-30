// Copyright (c) 2025 EngineWire Contributors
#include "Foundation/Diagnostics/McpLowMemory.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLowMemoryTest, "EngineWire.Foundation.LowMemory",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The numbers an editor had minutes before it ran out are told with the way out, once for each gigabyte that goes; those of
// an editor that is not the one that grew, or on a machine with room, are not. With hardly any left an import is refused.
bool FMcpLowMemoryTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpLowMemory;
    uint64 Told = MAX_uint64;
    TestEqual(TEXT("room left"), Text(20 * GB, 44 * GB, 32 * GB, Told), FString());
    const auto Two = [] { return 2; };
    TestEqual(TEXT("another program's memory"), Text(5 * GB, 10 * GB, 32 * GB, Told, Two), FString());
    TestTrue(TEXT("with hardly any left it is told to save"), Text(2 * GB, 10 * GB, 32 * GB, Told, Two).Contains(TEXT("2 unsaved level(s) and asset(s) are lost. Save now: control_editor save_all")));
    TestEqual(TEXT("once"), Text(2 * GB, 10 * GB, 32 * GB, Told, Two), FString());
    TestEqual(TEXT("and not with everything saved"), Text(GB, 10 * GB, 32 * GB, Told, [] { return 0; }), FString());
    Told = MAX_uint64;
    const FString Said = Text(5 * GB, 42 * GB, 32 * GB, Told);
    TestTrue(TEXT("both numbers are told"), Said.Contains(TEXT("42.0 GB")) && Said.Contains(TEXT("5.0 GB")));
    TestTrue(TEXT("and what to do"), Said.Contains(TEXT("save_all")) && Said.Contains(TEXT("restart_editor")));
    TestEqual(TEXT("not again with hardly less left"), Text(5 * GB - 1, 42 * GB, 32 * GB, Told), FString());
    TestFalse(TEXT("again once another gigabyte is gone"), Text(4 * GB, 43 * GB, 32 * GB, Told).IsEmpty());
    Text(9 * GB, 30 * GB, 32 * GB, Told);
    TestFalse(TEXT("and again after there was room"), Text(5 * GB, 42 * GB, 32 * GB, Told).IsEmpty());

    FPlatformMemoryStats Memory = FPlatformMemory::GetStats();
    Memory.UsedPhysical = Memory.TotalPhysical / 4;
    Memory.AvailableVirtual = 20 * GB;
    TestEqual(TEXT("with room an import starts"), Refusal(TEXT("The import"), Memory), FString());
    Memory.AvailableVirtual = GB;
#if !PLATFORM_WINDOWS
    Memory.UsedPhysical = Memory.TotalPhysical;
#endif
    TestTrue(TEXT("with hardly any left it does not"), Refusal(TEXT("The import"), Memory).StartsWith(TEXT("The import was not started")));

    // Two folders with saved models: the one that holds more is named. A save counts anew, and a model read again is another object.
    const auto Model = [](const TCHAR* Path) { return NewObject<UStaticMesh>(CreatePackage(Path), *FPackageName::GetShortName(Path), RF_Public); };
    UStaticMesh* const Big = Model(TEXT("/Temp/McpKeptCave/SM_Rock"));
    UStaticMesh* const Small = Model(TEXT("/Temp/McpKeptProps/SM_Crate"));
    NoteKept(*Small, 2 * GB);
    NoteKept(*Big, 5 * GB);
    TestTrue(TEXT("the folder that holds the most: ") + WayOut(), WayOut().Contains(TEXT("folderPath /Temp/McpKeptCave gives back about 5.0 GB, the source of 1 model(s)")));
    Big->AddSourceModel();
    Big->CreateMeshDescription(0)->CreateVertex();
    Big->CommitMeshDescription(0);
    NoteSaved(*Big->GetPackage());
    TestTrue(TEXT("saved with a source of one point, the other: ") + WayOut(), WayOut().Contains(TEXT("folderPath /Temp/McpKeptProps gives back about 2.0 GB")));
    Small->MarkAsGarbage();
    TestTrue(TEXT("and none where little is held"), WayOut().Contains(TEXT("the folderPath of what was imported")));
    return true;
}
#endif
