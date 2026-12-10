// What the request error capture makes of a handled ensure's report, line by line, as the 5.8 editor prints it: the
// LogOutputDevice run (between LogStats timing lines) and then the editor's copy from its Ensure Failed message log. The
// capture reads only warnings and errors, so the LogStats lines never reach it, and a report ends at its last frame.

#include "Core/Subsystem/McpEnsureReport.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpEnsureReportTest,
	"EngineWire.Diagnostics.EnsureReport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpEnsureReportTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using McpEnsureReport::ELine;
	const FName OutputDevice(TEXT("LogOutputDevice"));
	const FName Stats(TEXT("LogStats"));
	const TCHAR* const Condition = TEXT("Ensure condition failed: UVs.IsValidIndex(VertexData.UVIndex)  "
		"[File:./../Plugins/Interchange/Runtime/Source/Import/Private/Mesh/InterchangeOBJTranslator.cpp] [Line: 227] ");
	struct FLine
	{
		const TCHAR* Text;
		ELogVerbosity::Type Verbosity;
		FName Category;
		ELine Expected;
	};
	const FLine Lines[] = {
		{TEXT("FPlatformStackWalk::StackWalkAndDump -  0.003 s"), ELogVerbosity::Log, Stats, ELine::Other},
		{TEXT("=== Handled ensure: ==="), ELogVerbosity::Error, OutputDevice, ELine::Skip},
		{TEXT(""), ELogVerbosity::Error, OutputDevice, ELine::Skip},
		{Condition, ELogVerbosity::Error, OutputDevice, ELine::Condition},
		{TEXT("The mesh has a face without texture coordinates."), ELogVerbosity::Error, OutputDevice, ELine::Message},
		{TEXT("Stack: "), ELogVerbosity::Error, OutputDevice, ELine::Skip},
		{TEXT("[Callstack] 0x00007f4bc5eff2f1 libUnrealEditor-InterchangeImport.so!UnknownFunction(0x2ff2f0)"),
			ELogVerbosity::Error, OutputDevice, ELine::Skip},
		{TEXT("[Callstack] 0x0000000000234dfa UnrealEditor!_start(+0x29)"), ELogVerbosity::Error, OutputDevice, ELine::Skip},
		{TEXT(""), ELogVerbosity::Error, OutputDevice, ELine::Skip},
		{TEXT("FDebug::EnsureFailed -  0.022 s"), ELogVerbosity::Log, Stats, ELine::Other},
		{Condition, ELogVerbosity::Error, FName(TEXT("EnsureFailed")), ELine::Skip},
		{TEXT("Failed to import the mesh."), ELogVerbosity::Error, OutputDevice, ELine::Other},
		// A second ensure in the same call, one with no message: a warning of its own, and the error after it still counts.
		{TEXT("=== Handled ensure: ==="), ELogVerbosity::Error, OutputDevice, ELine::Skip},
		{TEXT(""), ELogVerbosity::Error, OutputDevice, ELine::Skip},
		{TEXT("Ensure condition failed: Mesh != nullptr  [File:./Mesh.cpp] [Line: 12] "), ELogVerbosity::Error, OutputDevice, ELine::Condition},
		{TEXT(""), ELogVerbosity::Error, OutputDevice, ELine::Skip},
		{TEXT("Stack: "), ELogVerbosity::Error, OutputDevice, ELine::Skip},
		{TEXT("[Callstack] 0x0000000000234dfa UnrealEditor!_start(+0x29)"), ELogVerbosity::Error, OutputDevice, ELine::Skip},
		{TEXT("Failed to build the mesh."), ELogVerbosity::Error, OutputDevice, ELine::Other},
	};
	uint8 State = 0;
	int32 Index = 0;
	for (const FLine& Line : Lines)
	{
		if (Line.Verbosity != ELogVerbosity::Error && Line.Verbosity != ELogVerbosity::Warning)
		{
			++Index; // the capture never reads it (FMcpRequestErrorDevice::Serialize)
			continue;
		}
		FString Text;
		const ELine Got = McpEnsureReport::Classify(Line.Text, Line.Verbosity, Line.Category, State, Text);
		TestEqual(*FString::Printf(TEXT("line %d (%s) is read as expected"), Index, Line.Text),
			static_cast<int32>(Got), static_cast<int32>(Line.Expected));
		if (Got == ELine::Condition)
		{
			TestTrue(TEXT("the condition keeps its file and line"),
				(Text.StartsWith(TEXT("UVs.IsValidIndex")) && Text.Contains(TEXT("[Line: 227]")))
				|| (Text.StartsWith(TEXT("Mesh != nullptr")) && Text.Contains(TEXT("[Line: 12]"))));
		}
		if (Got == ELine::Message)
		{
			TestEqual(TEXT("the ensure's own message"), Text, FString(TEXT("The mesh has a face without texture coordinates.")));
		}
		++Index;
	}
	return true;
}

#endif
