// Copyright (c) 2025 EngineWire Contributors

#include "HardSurface/Shapes/McpHsShapes.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpHsShapesTest, "EngineWire.Character.HardSurfaceShapes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
struct FHsMade
{
	McpHardSurface::FProgram Program;
	TArray<McpHardSurface::FInstance> Instances;
	McpSpatial::FMesh Mesh;
	FString Why, Code; // empty when it was built
};

FHsMade HsMake(const TCHAR* Parts)
{
	FHsMade Out;
	TSharedPtr<FJsonObject> Json, Stats;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString::Printf(TEXT(R"({"tolerance":0.1,"parts":[%s]})"), Parts)), Json);
	const auto Admit = [](int64, FString&, FString&) { return true; };
	if (McpHardSurface::ParseProgram(Json, Out.Program, Out.Why, Out.Code) && McpHardSurface::Expand(Out.Program, Out.Instances, Out.Why, Out.Code, nullptr, Admit) &&
		McpHardSurface::Evaluate(Out.Program, Out.Instances, false, Out.Mesh, Stats, Out.Why, Out.Code))
	{
		Out.Why.Reset(), Out.Code.Reset();
	}
	return Out;
}
} // namespace

// Rounded plates, turned profiles and tubes: each closed on its own, no more triangles than the budget counted, and a model of
// them all proved like any other. What cannot be made is refused with the reason, before anything is built.
bool FMcpHsShapesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpHardSurface;
	const FHsMade Panel = HsMake(TEXT(R"(
{"name":"plate","shape":"prism","profile":[[-40,-30],[40,-30],[40,30],[-40,30]],"cornerRadius":10,"height":8,"bevel":2},
{"name":"holes","shape":"cylinder","op":"subtract","radius":3,"height":20,"location":{"x":32,"y":22,"z":0},"radialCount":2},
{"name":"knob","shape":"lathe","profile":[[0,3],[18,3],[15,14],[17,22],[0,24]],"cornerRadius":2,"material":1},
{"name":"handle","shape":"tube","points":[[-30,0,3],[-34,0,20],[0,0,34],[34,0,20],[30,0,3]],"radius":3,"material":2},
{"name":"foot","shape":"cylinder","radius":6,"height":10,"bevel":2,"location":{"x":-30,"y":-20,"z":-7}},
{"name":"ring","shape":"tube","points":[[20,0,0],[0,20,0],[-20,0,0],[0,-20,0]],"radii":[2,3,2,3],"closed":true,"location":{"x":0,"y":0,"z":-4}},
{"name":"horn","shape":"tube","points":[[0,0,20],[0,4,40],[0,14,52]],"radii":[5,3,0],"flatEnds":true,"material":1},
{"name":"guard","shape":"tube","points":[[42.5,9,0],[49.5,9,2],[50.5,9,10],[43,9,16]],"radius":1.2,"closed":true,"location":{"x":-8,"y":0,"z":0}},
{"name":"hose","shape":"tube","points":[[-38,20,2],[-52,20,2],[-52,20,-14],[-44,20,-14],[-44,20,-30]],"radius":2.7,"material":2})"));
	if (!TestEqual(TEXT("a panel of all of them is built"), Panel.Why, FString()))
	{
		return false;
	}
	for (const FInstance& Each : Panel.Instances)
	{
		const FPart& Part = Panel.Program.Parts[Each.Part];
		const McpSpatial::FTopology Topology = McpSpatial::Analyze(*Each.Local, 1e-9, true);
		TestTrue(Part.Name + TEXT(" is closed and does not cross itself"), Topology.bManifold && Topology.SelfIntersections == 0);
		TestTrue(Part.Name + TEXT(" has no more triangles than were counted"), Each.Local->NumTriangles() <= PartTriangles(Part, Panel.Program.Tolerance, Panel.Program.HardAngleDeg));
	}
	TestEqual(TEXT("and its proof finds nothing"), FMcpRuleJudge::InWords(Audit(Panel.Mesh, &Panel.Program, Panel.Instances, FAuditOptions())->GetArrayField(TEXT("violations"))), FString());

	// A cylinder of radius 10 and height 20 whose rims are rounded by 4: flat on top, and a rim's corner cut off by the rounding.
	const FHsMade Drum = HsMake(TEXT(R"({"shape":"cylinder","radius":10,"height":20,"bevel":4})"));
	if (TestEqual(TEXT("a drum is built"), Drum.Why, FString()))
	{
		const auto Distance = [&Drum](double X, double Z) { return ProgramDistance(Drum.Program, Drum.Instances, FVector3d(X, 0.0, Z)); };
		TestTrue(TEXT("its top is where the cylinder's is"), FMath::IsNearlyEqual(Distance(0.0, 13.0), 3.0, 1e-6));
		TestTrue(TEXT("its rim is round"), FMath::IsNearlyEqual(Distance(10.0, 10.0), 4.0 * (FMath::Sqrt(2.0) - 1.0), 0.11));
	}
	// A plate thinner than twice its rim, with corners closer than their rounding: both take what room there is.
	const FHsMade Chip = HsMake(TEXT(R"({"shape":"prism","profile":[[0,0],[12,0],[12,6],[0,6]],"height":2,"cornerRadius":50,"bevel":9})"));
	TestTrue(TEXT("a chip rounded as far as it can be"), Chip.Why.IsEmpty() && McpSpatial::Analyze(Chip.Mesh, 1e-9, true).bManifold);

	const auto Refused = [](const TCHAR* Part) { return HsMake(Part).Why; };
	// Bent at right angles it takes the tightest bend it can; a corner of a few degrees is none.
	TestTrue(TEXT("a rod round a sharp corner"), Refused(TEXT(R"({"shape":"tube","points":[[0,0,0],[20,0,0],[1,2,0]],"radius":1})")).Contains(TEXT("more of them round the bend")));
	TestTrue(TEXT("a tube thicker than its bend"), Refused(TEXT(R"({"shape":"tube","points":[[0,0,0],[20,0,0],[20,4,0],[0,4,0]],"radius":5})")).Contains(TEXT("bends tighter than it is thick")));
	TestTrue(TEXT("one with no radius"), Refused(TEXT(R"({"shape":"tube","points":[[0,0,0],[20,0,0]]})")).Contains(TEXT("radii with one for each point")));
	TestTrue(TEXT("one with a radius too few"), Refused(TEXT(R"({"shape":"tube","points":[[0,0,0],[20,0,0]],"radii":[2]})")).Contains(TEXT("each of its 2 points")));
	TestTrue(TEXT("a profile past the axis it turns about"), Refused(TEXT(R"({"shape":"lathe","profile":[[-1,0],[10,0],[10,5]]})")).Contains(TEXT("below 0")));
	TestTrue(TEXT("a profile that crosses itself"), Refused(TEXT(R"({"shape":"prism","profile":[[0,0],[10,10],[10,0],[0,10]]})")).Contains(TEXT("crosses itself")));
	TestTrue(TEXT("a star drawn in one line, rounded"), Refused(TEXT(R"({"shape":"prism","profile":[[0,20],[12,-16],[-19,6],[19,6],[-12,-16]],"height":4,"cornerRadius":1})")).Contains(TEXT("crosses itself")));
	TestTrue(TEXT("and a turned profile that does"), Refused(TEXT(R"({"shape":"lathe","profile":[[0,0],[10,10],[10,0],[0,12]]})")).Contains(TEXT("crosses itself")));
	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
