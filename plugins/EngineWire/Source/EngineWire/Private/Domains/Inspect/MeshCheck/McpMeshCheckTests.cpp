// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Inspect/MeshCheck/McpMeshCheck.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMeshCheckTest, "EngineWire.Inspect.MeshCheck",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMeshCheckToldTest, "EngineWire.Inspect.MeshCheckTold",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A 100 cm cube at Offset: its corner K sits at x = K & 1, y = K & 2, z = K & 4. Each face's four corners are listed so
// that its triangles (a, b, c) and (a, c, d) face out as Unreal draws a front face: (c - a) x (b - a) points out.
// Reversed winds every triangle the other way; Split gives each face its own four corners (flat shading), which
// leaves every edge a seam; OpenTop leaves the top face out.
struct FMcpCheckCube
{
    FVector3f Offset = FVector3f::ZeroVector;
    bool bReversed = false;
    bool bSplit = false;
    bool bOpenTop = false;
};

void McpAppendCheckCube(const FMcpCheckCube& Cube, TArray<FVector3f>& Positions, TArray<int32>& Corners)
{
    static const int32 Faces[6][4] = {{4, 6, 7, 5}, {0, 1, 3, 2}, {1, 5, 7, 3}, {0, 2, 6, 4}, {2, 3, 7, 6}, {0, 4, 5, 1}};
    const auto Place = [&Cube, &Positions](int32 K)
    {
        Positions.Add(Cube.Offset + FVector3f((K & 1) ? 100.0f : 0.0f, (K & 2) ? 100.0f : 0.0f, (K & 4) ? 100.0f : 0.0f));
        return Positions.Num() - 1;
    };
    int32 Shared[8] = {};
    for (int32 K = 0; K < 8 && !Cube.bSplit; ++K)
    {
        Shared[K] = Place(K);
    }
    for (int32 Face = Cube.bOpenTop ? 1 : 0; Face < 6; ++Face)
    {
        int32 Quad[4];
        for (int32 K = 0; K < 4; ++K)
        {
            Quad[K] = Cube.bSplit ? Place(Faces[Face][K]) : Shared[Faces[Face][K]];
        }
        for (const int32 Third : {2, 3})
        {
            Corners.Append({Quad[0], Cube.bReversed ? Quad[Third] : Quad[Third - 1], Cube.bReversed ? Quad[Third - 1] : Quad[Third]});
        }
    }
}

McpMeshCheck::FReport McpCheckCubes(std::initializer_list<FMcpCheckCube> Cubes)
{
    TArray<FVector3f> Positions;
    TArray<int32> Corners;
    for (const FMcpCheckCube& Cube : Cubes)
    {
        McpAppendCheckCube(Cube, Positions, Corners);
    }
    return McpMeshCheck::Analyze(Positions, Corners);
}
} // namespace

// Known answers: a cube wound outward is one closed part, 1 m3, none inside out; the same cube with every triangle
// reversed is closed and consistent (no flipped edge) and one part inside out; split at every edge (flat shading) it reads
// the same through its seams; with its top left out it is open with one hole and judged neither way; of two cubes the
// inside-out one is listed first.
bool FMcpMeshCheckTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const McpMeshCheck::FReport Out = McpCheckCubes({FMcpCheckCube()});
    TestTrue(TEXT("outward: one closed part of 12 triangles"), Out.IsClosed() && Out.Parts.Num() == 1 && Out.Triangles == 12);
    TestEqual(TEXT("outward: none inside out"), Out.InsideOutParts, 0);
    TestEqual(TEXT("outward: no flipped edge"), Out.FlippedEdges, 0);
    TestEqual(TEXT("outward: 1 m3"), Out.Volume, 1000000.0, 1.0);

    FMcpCheckCube Reversed;
    Reversed.bReversed = true;
    const McpMeshCheck::FReport In = McpCheckCubes({Reversed});
    TestTrue(TEXT("reversed: still closed, its windings consistent"), In.IsClosed() && In.FlippedEdges == 0);
    TestEqual(TEXT("reversed: one part inside out"), In.InsideOutParts, 1);
    TestTrue(TEXT("reversed: the part is marked"), In.Parts.Num() == 1 && In.Parts[0].bInsideOut);
    TestEqual(TEXT("reversed: its size still counts as its volume"), In.Volume, 1000000.0, 1.0);

    FMcpCheckCube Split = Reversed;
    Split.bSplit = true;
    const McpMeshCheck::FReport Seams = McpCheckCubes({Split});
    TestTrue(TEXT("split: every edge a seam, closed"), Seams.IsClosed() && Seams.SeamEdges == 12 && Seams.Vertices == 8);
    TestEqual(TEXT("split: inside out through its seams"), Seams.InsideOutParts, 1);

    FMcpCheckCube Open;
    Open.bOpenTop = true;
    const McpMeshCheck::FReport Box = McpCheckCubes({Open});
    TestTrue(TEXT("open box: four open edges in one hole"), !Box.IsClosed() && Box.OpenEdges == 4 && Box.Holes == 1);
    TestEqual(TEXT("open box: an open part is not judged"), Box.InsideOutParts, 0);
    Open.bReversed = true;
    TestEqual(TEXT("open box reversed: still not judged"), McpCheckCubes({Open}).InsideOutParts, 0);

    FMcpCheckCube Far = Reversed;
    Far.Offset = FVector3f(100000.0f, 0.0f, 0.0f);
    const McpMeshCheck::FReport Two = McpCheckCubes({FMcpCheckCube(), Far});
    TestTrue(TEXT("two cubes: two parts, one inside out"), Two.Parts.Num() == 2 && Two.InsideOutParts == 1);
    TestTrue(TEXT("two cubes: the inside-out one is listed first, at its place"),
             Two.Parts.Num() == 2 && Two.Parts[0].bInsideOut && Two.Parts[0].Box.GetCenter().X > 50000.0);

    // Faces with their own corners on one edge, each running it up or down: one each way closes it, and a third is open there.
    const auto Fan = [](std::initializer_list<bool> Ups)
    {
        TArray<FVector3f> Positions;
        TArray<int32> Corners;
        for (const bool bUp : Ups)
        {
            const float Turn = 2.0f * Positions.Num() / 3.0f;
            Corners.Append({Positions.Num(), Positions.Num() + 1, Positions.Num() + 2});
            Positions.Append({FVector3f(0.0f, 0.0f, bUp ? 0.0f : 100.0f), FVector3f(0.0f, 0.0f, bUp ? 100.0f : 0.0f), FVector3f(100.0f * FMath::Cos(Turn), 100.0f * FMath::Sin(Turn), 50.0f)});
        }
        return McpMeshCheck::Analyze(Positions, Corners);
    };
    const McpMeshCheck::FReport Three = Fan({true, false, true});
    TestTrue(TEXT("three faces at an edge: one seam, and an open edge beside the six outside"), Three.SeamEdges == 1 && Three.OpenEdges == 7 && Three.FlippedEdges == 0);
    const McpMeshCheck::FReport Same = Fan({true, true});
    TestTrue(TEXT("two that run it the same way: a seam with a side flipped"), Same.SeamEdges == 1 && Same.OpenEdges == 4 && Same.FlippedEdges == 1);

    // Triangles apart from each other, the last Collapsed of them with two corners at one place.
    const auto Problem = [](int32 Triangles, int32 Collapsed, bool bSlowBuild)
    {
        TArray<FVector3f> Positions;
        TArray<int32> Corners;
        for (int32 Index = 0; Index < Triangles; ++Index)
        {
            const float X = static_cast<float>(Index), Up = Index < Triangles - Collapsed ? 1.0f : 0.0f;
            Corners.Append({Positions.Num(), Positions.Num() + 1, Positions.Num() + 2});
            Positions.Append({FVector3f(X, 0.0f, 0.0f), FVector3f(X, 1.0f, 0.0f), FVector3f(X, 1.0f, Up)});
        }
        return McpMeshCheck::CollapsedProblem(Positions, Corners, bSlowBuild);
    };
    TestTrue(TEXT("a mesh with a few collapsed triangles is not spoken of"), Problem(12000, 0, true).IsEmpty() && Problem(12000, 900, true).IsEmpty());
    TestTrue(TEXT("a fourth of it collapsed is, slow or not"), Problem(12000, 3000, false).StartsWith(TEXT("3000 of its 12000 triangles")));
    TestTrue(TEXT("a hundredth of a large one is where its build keeps them"),
             Problem(250000, 2500, true).Contains(TEXT("slow")) && Problem(250000, 2500, false).IsEmpty());

    TestEqual(TEXT("a corner past the positions reads nothing"), McpMeshCheck::Analyze({FVector3f::ZeroVector}, {0, 0, 1}).Triangles, 0);
    return true;
}

// An import tells of a mesh whose parts face inward, as a cave's do, and not again of its next version unless there are more of them.
bool FMcpMeshCheckToldTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UStaticMesh* const Mesh = NewObject<UStaticMesh>(CreatePackage(*(TEXT("/Temp/McpCave_") + FGuid::NewGuid().ToString(EGuidFormats::Digits))), TEXT("SM_Cave"));
    Mesh->AddSourceModel();
    const auto Import = [Mesh](int32 Inward)
    {
        TArray<FVector3f> Positions;
        TArray<int32> Corners;
        for (int32 At = 0; At < 3; ++At)
        {
            FMcpCheckCube Cube;
            Cube.Offset.X = 300.0f * At;
            Cube.bReversed = At < Inward;
            McpAppendCheckCube(Cube, Positions, Corners);
        }
        FMeshDescription& Made = *Mesh->CreateMeshDescription(0);
        FStaticMeshAttributes Attributes(Made);
        Attributes.Register();
        const FPolygonGroupID Group = Made.CreatePolygonGroup();
        TArray<FVertexInstanceID> Instances;
        for (const FVector3f& Position : Positions)
        {
            const FVertexID Vertex = Made.CreateVertex();
            Attributes.GetVertexPositions()[Vertex] = Position;
            Instances.Add(Made.CreateVertexInstance(Vertex));
        }
        for (int32 At = 0; At < Corners.Num(); At += 3)
        {
            Made.CreateTriangle(Group, {Instances[Corners[At]], Instances[Corners[At + 1]], Instances[Corners[At + 2]]});
        }
        const TSharedPtr<FJsonObject> Reply = MakeShared<FJsonObject>();
        McpMeshCheck::AppendInsideOutWarnings({Mesh}, Reply);
        return FString::Join(McpHandlerUtils::GetStringArrayField(Reply, TEXT("warnings")), TEXT("|"));
    };
    TestTrue(TEXT("a mesh with one part inward is told of"), Import(1).Contains(TEXT("has 1 inside-out part(s)")));
    TestEqual(TEXT("its next version is not"), Import(1), FString());
    TestTrue(TEXT("one with two is"), Import(2).Contains(TEXT("has 2 inside-out part(s)")));
    TestEqual(TEXT("a mended one has nothing to say"), Import(0), FString());
    TestTrue(TEXT("and once broken again it is told of again"), Import(1).Contains(TEXT("has 1 inside-out part(s)")));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
