// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Geometry/Spatial/McpSpatialDynamic.h"

#include "Dom/JsonObject.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"

namespace McpSpatialMeshes
{
// Unreal's front faces wind the other way from the core's (its GetTriNormal is (C - A) x (B - A)): every engine mesh
// has negative signed volume by the right-hand rule Manifold and the winding numbers use. Each triangle is turned on
// the way in and turned back on the way out, and a mirroring transform turns it once more.
McpSpatial::FMesh FromDynamicMesh(const UE::Geometry::FDynamicMesh3& Mesh, const FTransform& ToWorld)
{
    using UE::Geometry::FIndex3i;
    const UE::Geometry::FDynamicMeshAttributeSet* Attributes = Mesh.HasAttributes() ? Mesh.Attributes() : nullptr;
    const UE::Geometry::FDynamicMeshNormalOverlay* Normals = Attributes ? Attributes->PrimaryNormals() : nullptr;
    const UE::Geometry::FDynamicMeshColorOverlay* Colors = Attributes && Attributes->HasPrimaryColors() ? Attributes->PrimaryColors() : nullptr;
    const int32 UvLayers = Attributes ? FMath::Min(Attributes->NumUVLayers(), MaxUvLayers) : 0;
    const UE::Geometry::FDynamicMeshMaterialAttribute* Materials = Attributes && Attributes->HasMaterialID() ? Attributes->GetMaterialID() : nullptr;
    const bool bMirror = Mirrors(ToWorld);
    const int32 Props = PropsFor(UvLayers);

    McpSpatial::FMesh Out;
    Out.NumCornerProps = Props;
    Out.NormalProp = NormalProp;
    TArray<int32> VertexMap;
    VertexMap.Init(INDEX_NONE, Mesh.MaxVertexID());
    for (const int32 Vid : Mesh.VertexIndicesItr())
    {
        VertexMap[Vid] = Out.Positions.Add(ToWorld.TransformPosition(Mesh.GetVertex(Vid)));
    }
    Out.Indices.Reserve(Mesh.TriangleCount() * 3);
    Out.CornerProps.Reserve(Mesh.TriangleCount() * 3 * Props);
    for (const int32 Tid : Mesh.TriangleIndicesItr())
    {
        const FIndex3i Tri = Mesh.GetTriangle(Tid);
        const int32 Order[3] = {0, bMirror ? 1 : 2, bMirror ? 2 : 1};
        const FVector3d FaceNormal = WorldNormal(ToWorld, Mesh.GetTriNormal(Tid));
        const bool bHasNormals = Normals && Normals->IsSetTriangle(Tid);
        const bool bHasColors = Colors && Colors->IsSetTriangle(Tid);
        const FIndex3i NormalTri = bHasNormals ? Normals->GetTriangle(Tid) : FIndex3i::Invalid();
        const FIndex3i ColorTri = bHasColors ? Colors->GetTriangle(Tid) : FIndex3i::Invalid();
        for (int32 K = 0; K < 3; ++K)
        {
            const int32 C = Order[K];
            Out.Indices.Add(VertexMap[Tri[C]]);
            const FVector3d N = bHasNormals ? WorldNormal(ToWorld, FVector3d(Normals->GetElement(NormalTri[C]))) : FaceNormal;
            // The colour overlay, else the per-vertex colours (what set_vertex_color writes), else white.
            const FVector4f Color = bHasColors ? Colors->GetElement(ColorTri[C])
                                  : Mesh.HasVertexColors() ? FVector4f(Mesh.GetVertexColor(Tri[C]), 1.0f) : FVector4f(1.0f, 1.0f, 1.0f, 1.0f);
            Out.CornerProps.Append({N.X, N.Y, N.Z, static_cast<double>(Color.X), static_cast<double>(Color.Y), static_cast<double>(Color.Z),
                                    static_cast<double>(Color.W)});
            for (int32 L = 0; L < UvLayers; ++L)
            {
                const UE::Geometry::FDynamicMeshUVOverlay* Uvs = Attributes->GetUVLayer(L);
                const FVector2f Uv = Uvs->IsSetTriangle(Tid) ? Uvs->GetElement(Uvs->GetTriangle(Tid)[C]) : FVector2f::ZeroVector;
                Out.CornerProps.Append({static_cast<double>(Uv.X), static_cast<double>(Uv.Y)});
            }
        }
        Out.TriGroups.Add(Materials ? Materials->GetValue(Tid) : 0);
    }
    return Out;
}

void WidenUvLayers(McpSpatial::FMesh& Mesh, int32 UvLayers)
{
    const int32 From = Mesh.NumCornerProps;
    const int32 To = PropsFor(FMath::Min(UvLayers, MaxUvLayers));
    if (From >= To || From < UvProp) return;
    TArray<double> Wide;
    Wide.SetNumZeroed(Mesh.NumTriangles() * 3 * To);
    for (int32 C = 0; C < Mesh.NumTriangles() * 3; ++C)
        for (int32 K = 0; K < From; ++K) Wide[C * To + K] = Mesh.CornerProps[C * From + K];
    Mesh.CornerProps = MoveTemp(Wide);
    Mesh.NumCornerProps = To;
}

bool HasVertexColors(const McpSpatial::FMesh& Mesh)
{
    if (Mesh.NumCornerProps < UvProp || Mesh.CornerProps.Num() < Mesh.NumTriangles() * 3 * Mesh.NumCornerProps) return false;
    for (int32 C = 0; C < Mesh.NumTriangles() * 3; ++C)
        for (int32 K = 0; K < 4; ++K)
            if (Mesh.CornerProps[C * Mesh.NumCornerProps + ColorProp + K] != 1.0) return true;
    return false;
}

void ToDynamicMesh(const McpSpatial::FMesh& Mesh, const FTransform& ToWorld, UE::Geometry::FDynamicMesh3& Out)
{
    using UE::Geometry::FIndex3i;
    Out.Clear();
    Out.EnableTriangleGroups();
    Out.EnableAttributes();
    UE::Geometry::FDynamicMeshAttributeSet* Attributes = Out.Attributes();
    Attributes->EnableMaterialID();
    const bool bHasProps = Mesh.NumCornerProps >= UvProp && Mesh.CornerProps.Num() >= Mesh.NumTriangles() * 3 * Mesh.NumCornerProps;
    const int32 UvLayers = bHasProps ? UvLayersOf(Mesh) : 0;
    Attributes->SetNumUVLayers(FMath::Max(1, UvLayers));
    const bool bColored = bHasProps && HasVertexColors(Mesh);
    if (bColored) Attributes->EnablePrimaryColors();
    UE::Geometry::FDynamicMeshNormalOverlay* Normals = Attributes->PrimaryNormals();
    UE::Geometry::FDynamicMeshColorOverlay* Colors = bColored ? Attributes->PrimaryColors() : nullptr;
    UE::Geometry::FDynamicMeshMaterialAttribute* Materials = Attributes->GetMaterialID();
    const bool bMirror = Mirrors(ToWorld);

    TArray<int32> Vids;
    Vids.Reserve(Mesh.Positions.Num());
    for (const FVector3d& P : Mesh.Positions) Vids.Add(Out.AppendVertex(ToWorld.InverseTransformPosition(P)));
    // Overlay elements are shared by the corners of one vertex that carry the same value, so seams stay where the
    // attributes differ and nowhere else.
    TMap<TPair<int32, FVector3f>, int32> NormalElements;
    // Colours keyed as two 2-vectors: a hash of FVector4f is not in every engine version this builds for.
    TMap<TPair<int32, TPair<FVector2f, FVector2f>>, int32> ColorElements;
    TArray<TMap<TPair<int32, FVector2f>, int32>> UvElements;
    UvElements.SetNum(UvLayers);
    for (int32 T = 0; T < Mesh.NumTriangles(); ++T)
    {
        const int32 Order[3] = {0, bMirror ? 1 : 2, bMirror ? 2 : 1};
        FIndex3i Tri(Vids[Mesh.Indices[T * 3 + Order[0]]], Vids[Mesh.Indices[T * 3 + Order[1]]], Vids[Mesh.Indices[T * 3 + Order[2]]]);
        const int32 Group = Mesh.TriGroups.IsValidIndex(T) ? Mesh.TriGroups[T] : 0;
        int32 Tid = Out.AppendTriangle(Tri, Group);
        if (Tid == UE::Geometry::FDynamicMesh3::NonManifoldID)
        {
            // A third face on an edge (a mesh not yet repaired): its corners get vertices of their own, as the engine's
            // own mesh conversion does, so the face is kept, not dropped.
            for (int32 K = 0; K < 3; ++K) Tri[K] = Out.AppendVertex(Out.GetVertex(Tri[K]));
            Tid = Out.AppendTriangle(Tri, Group);
        }
        if (Tid < 0) continue; // a corner repeated: a face of no area
        Materials->SetValue(Tid, Group);
        if (!bHasProps) continue;
        FIndex3i NormalTri, ColorTri;
        TArray<FIndex3i, TInlineAllocator<MaxUvLayers>> UvTris;
        UvTris.SetNum(UvLayers);
        for (int32 K = 0; K < 3; ++K)
        {
            const double* Props = &Mesh.CornerProps[(T * 3 + Order[K]) * Mesh.NumCornerProps];
            const int32 Vid = Tri[K];
            const FVector3f N(LocalNormal(ToWorld, FVector3d(Props[NormalProp], Props[NormalProp + 1], Props[NormalProp + 2])));
            int32& NormalElement = NormalElements.FindOrAdd(TPair<int32, FVector3f>(Vid, N), INDEX_NONE);
            if (NormalElement == INDEX_NONE) NormalElement = Normals->AppendElement(N);
            NormalTri[K] = NormalElement;
            if (Colors)
            {
                const FVector4f Color(static_cast<float>(Props[ColorProp]), static_cast<float>(Props[ColorProp + 1]), static_cast<float>(Props[ColorProp + 2]),
                                      static_cast<float>(Props[ColorProp + 3]));
                const TPair<FVector2f, FVector2f> ColorKey(FVector2f(Color.X, Color.Y), FVector2f(Color.Z, Color.W));
                int32& ColorElement = ColorElements.FindOrAdd(TPair<int32, TPair<FVector2f, FVector2f>>(Vid, ColorKey), INDEX_NONE);
                if (ColorElement == INDEX_NONE) ColorElement = Colors->AppendElement(Color);
                ColorTri[K] = ColorElement;
            }
            for (int32 L = 0; L < UvLayers; ++L)
            {
                const FVector2f Uv(static_cast<float>(Props[UvProp + 2 * L]), static_cast<float>(Props[UvProp + 2 * L + 1]));
                int32& UvElement = UvElements[L].FindOrAdd(TPair<int32, FVector2f>(Vid, Uv), INDEX_NONE);
                if (UvElement == INDEX_NONE) UvElement = Attributes->GetUVLayer(L)->AppendElement(Uv);
                UvTris[L][K] = UvElement;
            }
        }
        Normals->SetTriangle(Tid, NormalTri);
        if (Colors) Colors->SetTriangle(Tid, ColorTri);
        for (int32 L = 0; L < UvLayers; ++L) Attributes->GetUVLayer(L)->SetTriangle(Tid, UvTris[L]);
    }
}

TSharedPtr<FJsonObject> TopologyJson(const McpSpatial::FTopology& T)
{
    TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
    J->SetBoolField(TEXT("manifold"), T.bManifold);
    J->SetBoolField(TEXT("closed"), T.bClosed);
    J->SetBoolField(TEXT("oriented"), T.bOriented);
    J->SetNumberField(TEXT("vertices"), T.Vertices);
    J->SetNumberField(TEXT("triangles"), T.Triangles);
    J->SetNumberField(TEXT("boundaryEdges"), T.BoundaryEdges);
    J->SetNumberField(TEXT("holes"), T.BoundaryLoops);
    J->SetNumberField(TEXT("nonManifoldEdges"), T.NonManifoldEdges);
    J->SetNumberField(TEXT("nonManifoldVertices"), T.NonManifoldVertices);
    J->SetNumberField(TEXT("flippedEdges"), T.InconsistentEdges);
    J->SetNumberField(TEXT("degenerateTriangles"), T.DegenerateTriangles);
    J->SetNumberField(TEXT("zeroAreaTriangles"), T.ZeroAreaTriangles);
    J->SetNumberField(TEXT("duplicateTriangles"), T.DuplicateTriangles);
    if (T.bSelfIntersectionsChecked) J->SetNumberField(TEXT("selfIntersections"), T.SelfIntersections);
    J->SetNumberField(TEXT("shells"), T.Components);
    J->SetNumberField(TEXT("volume"), FMath::RoundToDouble(T.Volume * 1000.0) / 1000.0);
    J->SetNumberField(TEXT("area"), FMath::RoundToDouble(T.Area * 1000.0) / 1000.0);
    if (T.bClosed) J->SetNumberField(TEXT("genus"), T.Genus);
    return J;
}

TSharedPtr<FJsonObject> RepairReportJson(const McpSpatial::FRepairReport& Report)
{
    const auto Round = [](double V) { return FMath::RoundToDouble(V * 1000.0) / 1000.0; };
    TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    Result->SetStringField(TEXT("tier"), Report.Tier);
    if (Report.bOutOfTime) Result->SetBoolField(TEXT("outOfTime"), true);
    Result->SetObjectField(TEXT("before"), TopologyJson(Report.Before));
    Result->SetObjectField(TEXT("after"), TopologyJson(Report.After));
    TArray<TSharedPtr<FJsonValue>> Shells;
    for (const McpSpatial::FShellRepair& Shell : Report.Shells)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("tier"), Shell.Tier);
        Row->SetNumberField(TEXT("triangles"), Shell.Triangles);
        if (!Shell.Reason.IsEmpty()) Row->SetStringField(TEXT("reason"), Shell.Reason);
        Shells.Add(MakeShared<FJsonValueObject>(Row));
    }
    Result->SetArrayField(TEXT("shells"), Shells);
    Result->SetNumberField(TEXT("weldedVertices"), Report.WeldedVertices);
    Result->SetNumberField(TEXT("removedDegenerate"), Report.RemovedDegenerate);
    Result->SetNumberField(TEXT("removedDuplicate"), Report.RemovedDuplicate);
    Result->SetNumberField(TEXT("splitVertices"), Report.SplitVertices);
    Result->SetNumberField(TEXT("flippedTriangles"), Report.FlippedTriangles);
    Result->SetNumberField(TEXT("holesFilled"), Report.HolesFilled);
    Result->SetNumberField(TEXT("droppedShells"), Report.DroppedShells);
    Result->SetNumberField(TEXT("maxDeviation"), Round(Report.MaxDeviation));
    Result->SetNumberField(TEXT("meanDeviation"), Round(Report.MeanDeviation));
    Result->SetNumberField(TEXT("maxClosure"), Round(Report.MaxClosure));
    if (Report.Diagonal > 0.0)
    {
        Result->SetNumberField(TEXT("relativeMaxDeviation"), FMath::RoundToDouble(Report.MaxDeviation / Report.Diagonal * 1e6) / 1e6);
        Result->SetBoolField(TEXT("withinTolerance"), Report.bWithinTolerance);
    }
    if (Report.RemeshEdgeLength > 0.0) Result->SetNumberField(TEXT("remeshEdgeLength"), Round(Report.RemeshEdgeLength));
    if (Report.SolidifyThickness > 0.0) Result->SetNumberField(TEXT("solidifyThickness"), Round(Report.SolidifyThickness));
    Result->SetNumberField(TEXT("seconds"), Round(Report.Seconds));
    if (!Report.ErrorCode.IsEmpty()) Result->SetStringField(TEXT("errorCode"), Report.ErrorCode);
    if (!Report.Error.IsEmpty()) Result->SetStringField(TEXT("error"), Report.Error);
    return Result;
}
} // namespace McpSpatialMeshes

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveMirroredNormals, "EngineWire.Preservation.MirroredNormals", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveMirroredNormals::RunTest(const FString&)
{
    UE::Geometry::FDynamicMesh3 Mesh;
    Mesh.AppendVertex(FVector3d(0,0,0)); Mesh.AppendVertex(FVector3d(1,0,0)); Mesh.AppendVertex(FVector3d(0,1,0));
    Mesh.AppendTriangle(0,1,2);
    FTransform Mirror = FTransform::Identity;
    Mirror.SetScale3D(FVector(-2,3,1));
    const auto A = McpSpatialMeshes::FromDynamicMesh(Mesh, FTransform::Identity);
    const auto B = McpSpatialMeshes::FromDynamicMesh(Mesh, Mirror);
    TestTrue(TEXT("mirroring X does not invert a Z normal"), A.CornerProps.Num() >= 3 && B.CornerProps.Num() >= 3 &&
        FMath::Abs(A.CornerProps[2]) > 0.99 && FMath::IsNearlyEqual(A.CornerProps[2], B.CornerProps[2]));
    return true;
}
#endif
