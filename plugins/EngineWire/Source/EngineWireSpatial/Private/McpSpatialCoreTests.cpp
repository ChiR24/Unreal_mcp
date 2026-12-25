// Copyright (c) 2025 EngineWire Contributors

#include "McpSpatialCore.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "McpSpatialGuard.h"
#include "Misc/AutomationTest.h"

#include <atomic>
#include <new>
#include <stdexcept>
#include <thread>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSpatialCoreTest, "EngineWire.Spatial.Core", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A 100 cm cube on 8 shared corners (corner C at x = C & 1, y = C & 2, z = C & 4), each face two triangles wound
// counter-clockwise seen from outside.
McpSpatial::FMesh Cube()
{
    static const int32 Faces[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    McpSpatial::FMesh Mesh;
    for (int32 C = 0; C < 8; ++C) Mesh.Positions.Add(FVector3d((C & 1) ? 100.0 : 0.0, (C & 2) ? 100.0 : 0.0, (C & 4) ? 100.0 : 0.0));
    for (const auto& Face : Faces) Mesh.Indices.Append({Face[0], Face[1], Face[2], Face[0], Face[2], Face[3]});
    return Mesh;
}

bool Refused(const McpSpatial::FResult& Result)
{
    return !Result.bOk && Result.ErrorCode == TEXT("INVALID_ARGUMENT") && !Result.Error.IsEmpty();
}
} // namespace

// A malformed mesh is refused at every entry point before the core indexes it; what the core throws (a failed
// allocation, or anything thrown on a worker thread) comes back as an error code on the calling thread.
bool FMcpSpatialCoreTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const McpSpatial::FMesh Sound = Cube();
    const McpSpatial::FResult Valid = McpSpatial::Validate(Sound);
    TestTrue(TEXT("the cube is a manifold"), Valid.bOk);
    TestEqual(TEXT("of 1e6 cubic cm"), Valid.Volume, 1.0e6, 1.0);
    const McpSpatial::FTopology Measured = McpSpatial::Analyze(Sound, 1e-6, true);
    TestTrue(TEXT("measured as a closed manifold, with no error"), Measured.bManifold && Measured.ErrorCode.IsEmpty());

    McpSpatial::FMesh Stray = Cube();
    Stray.Indices[7] = 8; // one past the last position
    TestTrue(TEXT("an index past the positions: Validate refuses"), Refused(McpSpatial::Validate(Stray)));
    TestTrue(TEXT("SelfUnion refuses"), Refused(McpSpatial::SelfUnion(Stray)));
    const McpSpatial::FBoolOperand Operands[] = {{&Sound, McpSpatial::EBoolOp::Union}, {&Stray, McpSpatial::EBoolOp::Difference}};
    const McpSpatial::FResult Cut = McpSpatial::Boolean(Operands);
    TestTrue(TEXT("Boolean refuses, naming the operand"), Refused(Cut) && Cut.FailedOperand == 1);
    McpSpatial::FMesh Repaired;
    McpSpatial::FRepairReport Report;
    TestFalse(TEXT("Repair refuses"), McpSpatial::Repair(Stray, McpSpatial::FRepairOptions(), Repaired, Report));
    TestTrue(TEXT("with INVALID_ARGUMENT and an empty output"), Report.ErrorCode == TEXT("INVALID_ARGUMENT") && Repaired.Indices.Num() == 0);
    TestEqual(TEXT("Analyze refuses"), McpSpatial::Analyze(Stray, 1e-6, false).ErrorCode, FString(TEXT("INVALID_ARGUMENT")));
    McpSpatial::FWindingNumber Tree;
    TestFalse(TEXT("the winding numbers are not built over it"), Tree.Build(Stray.Positions, Stray.Indices));
    TestTrue(TEXT("and the tree stays empty"), Tree.IsEmpty());
    TestTrue(TEXT("over the sound cube they are"), Tree.Build(Sound.Positions, Sound.Indices) && FMath::IsNearlyEqual(Tree.Query(FVector3d(50.0)), 1.0, 1e-6));

    // Two cubes passing through each other, and a stop flag: set, nothing is taken for a finished measurement.
    McpSpatial::FMesh Two = Cube();
    for (int32 V = 0; V < 8; ++V) Two.Positions.Add(Two.Positions[V] + FVector3d(50.0, 30.0, 20.0));
    for (int32 I = 0; I < 36; ++I) Two.Indices.Add(Two.Indices[I] + 8);
    std::atomic<bool> Stop{true};
    TestEqual(TEXT("a stopped Analyze answers CANCELLED"), McpSpatial::Analyze(Two, 1e-6, true, &Stop).ErrorCode, FString(TEXT("CANCELLED")));
    TestEqual(TEXT("a stopped crossing scan answers no pair"), McpSpatial::CrossingTriangles(Two, 1e-6, 100000, &Stop).Num(), 0);
    McpSpatial::FWindingNumber Halted;
    TestFalse(TEXT("a stopped tree is not built"), Halted.Build(Two.Positions, Two.Indices, 2.0, 2, &Stop));
    TestTrue(TEXT("and stays empty"), Halted.IsEmpty());
    Stop = false;
    const McpSpatial::FTopology Crossed = McpSpatial::Analyze(Two, 1e-6, true, &Stop);
    TestTrue(TEXT("left clear, Analyze counts the crossing faces"), Crossed.ErrorCode.IsEmpty() && Crossed.SelfIntersections > 0);
    TestTrue(TEXT("the scan names them"), McpSpatial::CrossingTriangles(Two, 1e-6, 100000, &Stop).Num() > 0);
    // A block standing on the cube, its corners rounded a hair into the top: a touch. Sunk in deeper than the weld it crosses.
    for (const double Sunk : {1e-5, 1e-2})
    {
        McpSpatial::FMesh Standing = Cube();
        for (int32 V = 0; V < 8; ++V) Standing.Positions.Add(Standing.Positions[V] * 0.3 + FVector3d(20.0, 25.0, 100.0 - Sunk));
        for (int32 I = 0; I < 36; ++I) Standing.Indices.Add(Standing.Indices[I] + 8);
        const bool bCrosses = Sunk > 1e-4;
        TestTrue(TEXT("a crossing no deeper than the weld is a touch"), (McpSpatial::Analyze(Standing, 1e-4, true).SelfIntersections > 0) == bCrosses);
        TestTrue(TEXT("to the scan as well"), (McpSpatial::CrossingTriangles(Standing, 1e-4).Num() > 0) == bCrosses);
    }
    TestTrue(TEXT("and the tree is built"), Halted.Build(Two.Positions, Two.Indices, 2.0, 2, &Stop) && !Halted.IsEmpty());
    // The exact repair unions the two within MaxOutputTriangles, refused before the union runs when they cross too much.
    McpSpatial::FRepairOptions Bounded;
    Bounded.Mode = McpSpatial::ERepairMode::Exact;
    Bounded.MaxOutputTriangles = 30;
    McpSpatial::FMesh Joined;
    McpSpatial::FRepairReport Joining;
    TestTrue(TEXT("their union is refused past 30 triangles"), !McpSpatial::Repair(Two, Bounded, Joined, Joining) && Joining.ErrorCode == TEXT("RESULT_TOO_LARGE"));
    Bounded.MaxOutputTriangles = 4000000;
    TestTrue(TEXT("and made within the default"), McpSpatial::Repair(Two, Bounded, Joined, Joining) && Joining.ErrorCode.IsEmpty() && Joined.NumTriangles() > 0);
    // Raised while the scan runs, the stop ends it within a moment, with no pair: 60000 parallel triangles (every box
    // overlaps every other, no pair crosses, so the sweep alone would take seconds), and 60000 copies of one triangle
    // scaled about its box centre (parallel planes, one box centre for all: the tree is a single leaf).
    const auto StopsMidScan = [this](const TCHAR* What, const McpSpatial::FMesh& Mesh)
    {
        bool bRunning = false;
        int32 Found = -1;
        double Took = 0.0;
        for (int32 Try = 0; Try < 3 && (Try == 0 || Took >= 0.1); ++Try) // best of three: a busy machine takes the thread off its core
        {
            std::atomic<bool> Late{false};
            std::atomic<double> Ended{0.0};
            std::thread Scan([&Mesh, &Late, &Ended, &Found] { Found = McpSpatial::CrossingTriangles(Mesh, -1.0, 100000, &Late).Num(); Ended = FPlatformTime::Seconds(); });
            FPlatformProcess::Sleep(0.3f);
            bRunning = Ended.load() == 0.0;
            const double Raised = FPlatformTime::Seconds();
            Late = true;
            Scan.join();
            Took = Ended.load() - Raised;
        }
        TestTrue(FString::Printf(TEXT("%s: a stop raised mid-scan ends it (%.1f ms after) with no pair"), What, Took * 1000.0), bRunning && Found == 0 && Took < 0.1);
    };
    McpSpatial::FMesh Stack, Nested;
    for (int32 I = 0; I < 60000; ++I)
    {
        const double R = 1.0 + I * 1e-4;
        Stack.Positions.Append({FVector3d(0, 0, I * 1e-5), FVector3d(10, 0, I * 1e-5 + 5), FVector3d(0, 10, I * 1e-5 + 5)});
        Nested.Positions.Append({FVector3d(-R, -R, -R), FVector3d(R, -R, R), FVector3d(-R, R, R)});
        Stack.Indices.Append({3 * I, 3 * I + 1, 3 * I + 2});
    }
    Nested.Indices = Stack.Indices;
    StopsMidScan(TEXT("parallel stack"), Stack);
    StopsMidScan(TEXT("one box centre"), Nested);

    McpSpatial::FMesh Partial = Cube();
    Partial.Indices.Pop();
    TestTrue(TEXT("indices that are not whole triangles: refused"), Refused(McpSpatial::Validate(Partial)));

    McpSpatial::FMesh Short = Cube();
    Short.NumCornerProps = 3; // and no CornerProps
    TestTrue(TEXT("corner attributes short of 3 per corner: refused"), Refused(McpSpatial::Validate(Short)));
    TestTrue(TEXT("Analyze reads only positions and triangles"), McpSpatial::Analyze(Short, 1e-6, false).ErrorCode.IsEmpty());
    McpSpatial::FMesh Groups = Cube();
    Groups.TriGroups = {0, 1};
    TestTrue(TEXT("groups that are not one per triangle: refused"), Refused(McpSpatial::Validate(Groups)));
    McpSpatial::FMesh Normal = Cube();
    Normal.NormalProp = 0; // with no corner attributes to hold it
    TestTrue(TEXT("a normal outside the corner attributes: refused"), Refused(McpSpatial::Validate(Normal)));

    // A worker's exception is rethrown on the calling thread, after ParallelFor returns.
    bool bCaught = false;
    try
    {
        McpSpatial::Guard::ParallelFor(4096, [](size_t I) {
            if (I == 3000) throw std::runtime_error("worker 3000");
        });
    }
    catch (const std::runtime_error& Error)
    {
        bCaught = FString(UTF8_TO_TCHAR(Error.what())) == TEXT("worker 3000");
    }
    TestTrue(TEXT("a worker's exception reaches the caller"), bCaught);

    FString Code, Text;
    try
    {
        throw std::bad_alloc();
    }
    catch (...)
    {
        McpSpatial::Guard::DescribeCurrentException(Code, Text);
    }
    TestEqual(TEXT("a failed allocation is OUT_OF_MEMORY"), Code, FString(TEXT("OUT_OF_MEMORY")));
    try
    {
        throw std::length_error("too long");
    }
    catch (...)
    {
        McpSpatial::Guard::DescribeCurrentException(Code, Text);
    }
    TestTrue(TEXT("any other std::exception is EXCEPTION with its text"), Code == TEXT("EXCEPTION") && Text == TEXT("too long"));
    try
    {
        throw 7;
    }
    catch (...)
    {
        McpSpatial::Guard::DescribeCurrentException(Code, Text);
    }
    TestEqual(TEXT("and so is anything else thrown"), Code, FString(TEXT("EXCEPTION")));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveSharedCorner, "EngineWire.Preservation.SharedCorner", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveSharedCorner::RunTest(const FString&)
{
    McpSpatial::FMesh Mesh;
    Mesh.Positions = {FVector3d(0,0,0), FVector3d(4,0,0), FVector3d(0,4,0), FVector3d(1,1,-2), FVector3d(1,1,2)};
    Mesh.Indices = {0,1,2,0,3,4};
    TestTrue(TEXT("interiors cross away from shared corner"), McpSpatial::Analyze(Mesh, 1e-6, true).SelfIntersections == 1);
    Mesh.Positions[3].X = Mesh.Positions[4].X = -1;
    TestTrue(TEXT("corner contact alone is legal"), McpSpatial::Analyze(Mesh, 1e-6, true).SelfIntersections == 0);
    Mesh.Indices = {0,1,1};
    TestFalse(TEXT("no usable faces is not closed"), McpSpatial::Analyze(Mesh, 1e-6, false).bClosed);
    return true;
}
#endif
