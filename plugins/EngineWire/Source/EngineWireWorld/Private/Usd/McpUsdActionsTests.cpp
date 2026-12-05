// Copyright (c) 2025 EngineWire Contributors

#include "McpUsdBridge.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpUsdVerifyTest, "EngineWire.World.UsdVerify",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A 100 cm cube, its quads counter-clockwise seen from outside (USD's right-handed default); Reverse winds every one the
// other way, Counts may be given wrong.
FString Cube(const TCHAR* Name, bool bReverse, const TCHAR* Counts = TEXT("4, 4, 4, 4, 4, 4"))
{
	const TCHAR* Out = TEXT("0, 2, 3, 1, 4, 5, 7, 6, 0, 1, 5, 4, 2, 6, 7, 3, 0, 4, 6, 2, 1, 3, 7, 5");
	const TCHAR* In = TEXT("1, 3, 2, 0, 6, 7, 5, 4, 4, 5, 1, 0, 3, 7, 6, 2, 2, 6, 4, 0, 5, 7, 3, 1");
	return FString::Printf(TEXT("    def Mesh \"%s\"\n    {\n        float3[] extent = [(0, 0, 0), (100, 100, 100)]\n        int[] faceVertexCounts = [%s]\n")
		TEXT("        int[] faceVertexIndices = [%s]\n")
		TEXT("        point3f[] points = [(0, 0, 0), (100, 0, 0), (0, 100, 0), (100, 100, 0), (0, 0, 100), (100, 0, 100), (0, 100, 100), (100, 100, 100)]\n")
		TEXT("        color3f[] primvars:displayColor = [(0.5, 0.5, 0.5)]\n        texCoord2f[] primvars:st = [(0, 0)] (\n            interpolation = \"constant\"\n        )\n    }\n"),
		Name, Counts, bReverse ? In : Out);
}

// Writes the file, then verifies it through the OpenUSD reader EngineWireUSD offers.
FMcpUsdReport Verify(const FString& Body, const TCHAR* Metadata = TEXT("    metersPerUnit = 0.01\n    upAxis = \"Z\"\n"))
{
	FMcpUsdReport Report;
	// A new name each time: OpenUSD keeps a layer it has open by its path.
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EngineWireTests"), FGuid::NewGuid().ToString() + TEXT(".usda")));
	FFileHelper::SaveStringToFile(FString(TEXT("#usda 1.0\n(\n")) + Metadata + TEXT(")\n\ndef Xform \"World\"\n{\n") + Body + TEXT("}\n"), *Path);
	FString Error;
	IMcpUsdBridge::Get()->VerifyFile(Path, Report, Error);
	IFileManager::Get().Delete(*Path);
	return Report;
}

const FMcpUsdFinding* Find(const FMcpUsdReport& Report, const TCHAR* Check)
{
	return Report.Findings.FindByPredicate([Check](const FMcpUsdFinding& Each) { return Each.Check == Check; });
}

bool HasProblems(const FMcpUsdReport& Report)
{
	return Report.Findings.ContainsByPredicate([](const FMcpUsdFinding& Each) { return Each.bProblem; });
}
} // namespace

bool FMcpUsdVerifyTest::RunTest(const FString& Parameters)
{
	if (!IMcpUsdBridge::Get())
	{
		AddInfo(TEXT("This build has no OpenUSD reader (EngineWireUSD without the SDK): nothing to check."));
		return true;
	}
	const FMcpUsdReport Sound = Verify(Cube(TEXT("Box"), false));
	for (const FMcpUsdFinding& Each : Sound.Findings)
	{
		TestFalse(FString::Printf(TEXT("a sound cube: no problem (%s at %s)"), *Each.Check, *FString::Join(Each.At, TEXT(", "))), Each.bProblem);
	}
	TestNull(TEXT("a sound cube: units declared"), Find(Sound, TEXT("units_unset")));

	const FMcpUsdReport InsideOut = Verify(Cube(TEXT("Box"), true));
	const FMcpUsdFinding* Turned = Find(InsideOut, TEXT("inside_out"));
	TestTrue(TEXT("a cube wound inward: inside_out names it"), Turned && Turned->bProblem && Turned->At.Num() == 1 && Turned->At[0].StartsWith(TEXT("/World/Box")));

	const FMcpUsdReport Miscounted = Verify(Cube(TEXT("Box"), false, TEXT("4, 4, 4, 4, 4, 3")));
	const FMcpUsdFinding* Topology = Find(Miscounted, TEXT("bad_topology"));
	TestTrue(TEXT("counts that miss a corner: bad_topology"), Topology && Topology->At.Num() == 1 && Topology->At[0].Contains(TEXT("23 corners")));

	const FMcpUsdReport Bare = Verify(Cube(TEXT("Box"), false), TEXT(""));
	TestNotNull(TEXT("no metersPerUnit: units_unset"), Find(Bare, TEXT("units_unset")));
	TestNotNull(TEXT("no upAxis: up_axis_unset"), Find(Bare, TEXT("up_axis_unset")));
	TestFalse(TEXT("undeclared units are a note, not a problem"), HasProblems(Bare));

	const FMcpUsdReport Missing = Verify(TEXT("    def Xform \"Lamp\" (\n        prepend references = @./nowhere.usda@\n    )\n    {\n    }\n"));
	TestNotNull(TEXT("a reference to no file: composition"), Find(Missing, TEXT("composition")));
	return true;
}
#endif
