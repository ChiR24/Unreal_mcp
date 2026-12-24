// McpGeometryPolygonInputTests.cpp — a cage laid out many times is held to the most faces one call appends, as one drawn by
// hand is: a closed cage has twice as many faces as points, so the points alone let too many through.

#include "Domains/Geometry/McpGeometryHandlers.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Misc/AutomationTest.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGeometryRepeatedCageTest, "EngineWire.Geometry.RepeatedCage",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpGeometryRepeatedCageTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    // An octahedron, 6 points and 8 faces, in Rows rows of 60.
    const auto Laid = [this](int32 Rows, McpGeometryHandlers::FAppendPolygonsInput& Out, FString& Why)
    {
        TSharedPtr<FJsonObject> Payload;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString::Printf(TEXT(R"({
"vertices": [{"x": 50, "y": 0, "z": 0}, {"x": -50, "y": 0, "z": 0}, {"x": 0, "y": 50, "z": 0}, {"x": 0, "y": -50, "z": 0}, {"x": 0, "y": 0, "z": 50}, {"x": 0, "y": 0, "z": -50}],
"faces": [[0, 2, 4], [2, 1, 4], [1, 3, 4], [3, 0, 4], [2, 0, 5], [1, 2, 5], [3, 1, 5], [0, 3, 5]],
"repeat": {"count": 60, "offset": {"x": 200, "y": 0, "z": 0}, "rows": %d, "rowOffset": {"x": 0, "y": 200, "z": 0}}})"), Rows)), Payload);
        return TestTrue(TEXT("the test's own JSON"), Payload.IsValid()) && McpGeometryHandlers::ParseAppendPolygonsInput(Payload, Out, Why);
    };
    McpGeometryHandlers::FAppendPolygonsInput Few, Many;
    FString Why;
    TestTrue(TEXT("120 of them are laid out ") + Why, Laid(2, Few, Why) && Few.Vertices.Num() == 720 && Few.Faces.Num() == 960);
    TestFalse(TEXT("2,700 come to 16,200 points and 21,600 faces"), Laid(45, Many, Why));
    TestTrue(TEXT("which are the faces' fault: ") + Why, Why.Contains(TEXT("20000 faces")));
    return true;
}
#endif
