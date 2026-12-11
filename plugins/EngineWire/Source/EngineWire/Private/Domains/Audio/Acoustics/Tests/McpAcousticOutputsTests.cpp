// Copyright (c) 2025 EngineWire Contributors

// What a compile writes: a volume's priority that truly outranks, and outputs owned by the compile and map that made
// them, put back as they were when a later step fails.

#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Acoustics/Outputs/McpAcousticOutputs.h"
#include "Misc/AutomationTest.h"
#include "Sound/ReverbEffect.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticPriorityTest, "EngineWire.Audio.AcousticPlace.Priority", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// One more where one more is more; the next float where one more rounds back (2^24); nothing past the last float.
bool FMcpAcousticPriorityTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    TestEqual(TEXT("one over 3"), McpAcousticPlace::NextPriority(3.0f).Get(0.0f), 4.0f);
    const float Wide = 16777216.0f;
    TestTrue(TEXT("over 2^24, strictly greater"), McpAcousticPlace::NextPriority(Wide).Get(0.0f) > Wide);
    TestFalse(TEXT("nothing over the last float"), McpAcousticPlace::NextPriority(TNumericLimits<float>::Max()).IsSet());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticOutputsTest, "EngineWire.Audio.AcousticOutputs.Owned", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// An output another owner made is refused; its own owner takes it back, refused while it holds unsaved changes, and
// a failure after the write puts its values back.
bool FMcpAcousticOutputsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Folder = TEXT("/Temp/EngineWireTests/AcousticOutputs"), Name = TEXT("RE_Owned");
    FString Error, Code;
    McpAcousticOutputs::FOutputs First(TEXT("test:a@/Temp/Map"));
    UReverbEffect* Made = First.Take<UReverbEffect>(Folder, Name, Error, Code);
    if (!TestNotNull(FString::Printf(TEXT("a new output is made (%s)"), *Error), Made))
    {
        return false;
    }
    Made->DecayTime = 2.0f;
    First.Keep();
    McpAcousticOutputs::FOutputs Other(TEXT("test:b@/Temp/Map"));
    TestFalse(TEXT("another owner's output is refused"), Other.Check(Folder, Name, UReverbEffect::StaticClass(), Error, Code));
    TestEqual(TEXT("as ASSET_EXISTS"), Code, FString(TEXT("ASSET_EXISTS")));
    McpAcousticOutputs::FOutputs Same(TEXT("test:a@/Temp/Map"));
    TestFalse(TEXT("its own output with unsaved changes is refused"), Same.Check(Folder, Name, UReverbEffect::StaticClass(), Error, Code));
    TestEqual(TEXT("as DIRTY_PACKAGES"), Code, FString(TEXT("DIRTY_PACKAGES")));
    Made->GetOutermost()->SetDirtyFlag(false);
    UReverbEffect* Again = Same.Take<UReverbEffect>(Folder, Name, Error, Code);
    TestTrue(TEXT("its own clean output is taken back"), Again == Made);
    if (Again)
    {
        Again->DecayTime = 9.0f;
        Same.Restore();
        TestEqual(TEXT("a failure after the write puts its value back"), Made->DecayTime, 2.0f);
        TestFalse(TEXT("and leaves it clean"), Made->GetOutermost()->IsDirty());
    }
    Made->ClearFlags(RF_Public | RF_Standalone);
    Made->MarkAsGarbage();
    return true;
}
#endif
