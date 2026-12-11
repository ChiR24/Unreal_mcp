// McpMissingReferencesTests.cpp — a soft reference to a path nothing answers to is reported as a warning naming it and
// what holds it; one to an asset that exists is not. Saves held together are judged once the outermost hold ends.

#include "Safety/McpMissingReferences.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GameMapsSettings.h"
#include "Misc/AutomationTest.h"
#include "HAL/ThreadSafeCounter.h"
#include "Misc/OutputDeviceRedirector.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpMissingReferencesTest,
	"EngineWire.Safety.MissingReferences",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpMissingReferencesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// A content package that never reaches disk: the check skips the transient package and /Temp.
	UPackage* Package = CreatePackage(TEXT("/Game/McpMissingRefsTest"));
	UGameMapsSettings* Holder = NewObject<UGameMapsSettings>(Package, TEXT("Holder"), RF_Transient);
	Holder->EditorStartupMap = FSoftObjectPath(TEXT("/Game/McpNoSuchFolder/NoSuchMap.NoSuchMap"));
	// 0: at least once (the holder's other settings come from the project's config and are not this test's). One
	// pattern for the path and its holder: a log line counts toward the first expected message it matches only, so a
	// second pattern on the same line never sees it. The patterns are regular expressions on every engine, so the
	// parenthesis before "held by" is matched by a dot.
	AddExpectedError(TEXT("McpNoSuchFolder/NoSuchMap.NoSuchMap, which is not an asset in this project .held by Holder.EditorStartupMap"),
	                 EAutomationExpectedErrorFlags::Contains, 0);
	McpWarnMissingReferences(Holder, EMcpMissingReferenceCheck::Compile);
	// An engine asset that exists: nothing to say about it.
	Holder->EditorStartupMap = FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube"));
	McpWarnMissingReferences(Holder, EMcpMissingReferenceCheck::Save);
	Holder->MarkAsGarbage();
	Package->MarkAsGarbage();
	return true;
}

namespace
{
// Counts the log lines that name Needle while it lives. Taken as each line is logged: a device the log may only call
// on its own thread gets buffered lines later, after the count was read.
struct FMcpLinesNaming : public FOutputDevice
{
    explicit FMcpLinesNaming(const TCHAR* InNeedle) : Needle(InNeedle) { GLog->AddOutputDevice(this); }
    virtual ~FMcpLinesNaming() override { GLog->RemoveOutputDevice(this); }
    virtual bool CanBeUsedOnAnyThread() const override { return true; }
    virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
    virtual void Serialize(const TCHAR* V, ELogVerbosity::Type, const FName&) override
    {
        if (FCString::Strstr(V, Needle))
        {
            Count.Increment();
        }
    }
    const TCHAR* Needle;
    FThreadSafeCounter Count;
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpMissingReferencesAfterSavesTest,
	"EngineWire.Safety.MissingReferences.AfterSaves",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A package saved while a hold lives is judged when the outermost hold ends, not at its own save: by then the package it
// points at (an import's material, saved after its mesh) is on disk too. One never saved is still named, once.
bool FMcpMissingReferencesAfterSavesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UPackage* Target = CreatePackage(TEXT("/Game/McpMissingRefsTestTarget"));
	UGameMapsSettings* Pointed = NewObject<UGameMapsSettings>(Target, TEXT("Pointed"), RF_Transient);
	UPackage* Package = CreatePackage(TEXT("/Game/McpMissingRefsTestHolder"));
	UGameMapsSettings* Holder = NewObject<UGameMapsSettings>(Package, TEXT("Holder"), RF_Transient);
	Holder->EditorStartupMap = FSoftObjectPath(Pointed);
	AddExpectedError(TEXT("McpMissingRefsTestTarget.Pointed, which exists only in memory .never saved. .held by Holder.EditorStartupMap"),
	                 EAutomationExpectedErrorFlags::Contains, 1);
	FMcpLinesNaming Lines(TEXT("McpMissingRefsTestTarget.Pointed, which exists only in memory"));
	{
		const FMcpCheckReferencesAfterSaves Outer;
		{
			const FMcpCheckReferencesAfterSaves Inner;
			McpWarnMissingReferences(Holder, EMcpMissingReferenceCheck::Save);
			McpWarnMissingReferences(Package, EMcpMissingReferenceCheck::Save);
		}
		TestEqual(TEXT("nothing is said while a hold lives, the inner one ended"), Lines.Count.GetValue(), 0);
	}
	TestEqual(TEXT("the package is judged once, when the outermost hold ends"), Lines.Count.GetValue(), 1);
	Holder->MarkAsGarbage();
	Pointed->MarkAsGarbage();
	Package->MarkAsGarbage();
	Target->MarkAsGarbage();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
