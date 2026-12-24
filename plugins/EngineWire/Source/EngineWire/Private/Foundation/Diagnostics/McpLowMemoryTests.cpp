// Copyright (c) 2025 EngineWire Contributors
#include "Foundation/Diagnostics/McpLowMemory.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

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
    TestEqual(TEXT("another program's memory"), Text(5 * GB, 10 * GB, 32 * GB, Told), FString());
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
    return true;
}
#endif
