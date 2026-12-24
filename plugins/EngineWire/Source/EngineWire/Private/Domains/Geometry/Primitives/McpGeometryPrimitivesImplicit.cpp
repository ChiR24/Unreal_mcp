#include "Domains/Geometry/McpGeometryHandlers.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Domains/Geometry/Primitives/McpGeometrySdfCopies.h"
#include "Domains/Geometry/Primitives/McpGeometrySdfField.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Generators/MarchingCubes.h"

// create_sdf: shapes blended as signed distance fields and meshed by the engine's
// marching cubes. Organic forms - a helmet with a filleted visor recess, a mitten
// hand, a sneaker - come out of one call with soft fillets where parts meet, which
// no boolean of primitives gives.
namespace McpGeometryHandlers
{
namespace
{
// Reads shapes[]; returns the refusal text, empty when every shape is usable.
FString ReadShapes(const TSharedPtr<FJsonObject>& Payload, TArray<McpGeometrySdf::FShape>& Out)
{
    using McpGeometrySdf::EShape;
    using McpGeometrySdf::EOp;
    static const TMap<FString, EShape> Types = {{TEXT("sphere"), EShape::Sphere}, {TEXT("ellipsoid"), EShape::Ellipsoid},
        {TEXT("box"), EShape::Box}, {TEXT("capsule"), EShape::Capsule}, {TEXT("cylinder"), EShape::Cylinder},
        {TEXT("torus"), EShape::Torus}, {TEXT("cone"), EShape::Cone}};
    static const TMap<FString, EOp> Ops = {{TEXT("union"), EOp::Union}, {TEXT("subtract"), EOp::Subtract}, {TEXT("intersect"), EOp::Intersect}};
    // The sizes each type reads (radius is the ellipsoid's and the box's default). Any other size was dropped
    // silently: extent on a cylinder made the default radius-50 one.
    static const TMap<FString, FString> Reads = {{TEXT("sphere"), TEXT("radius")}, {TEXT("ellipsoid"), TEXT("radii, radius")}, {TEXT("box"), TEXT("extent, rounding, radius")},
        {TEXT("capsule"), TEXT("radius, length")}, {TEXT("cylinder"), TEXT("radius, length, rounding")}, {TEXT("torus"), TEXT("radius, thickness")}, {TEXT("cone"), TEXT("radius, topRadius, length")}};
    static const TArray<FString> Sizes = {TEXT("radius"), TEXT("radii"), TEXT("extent"), TEXT("rounding"), TEXT("length"), TEXT("topRadius"), TEXT("thickness")};
    const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
    // The field skips every shape whose blend cannot reach a sample point, so cost follows the shapes near the
    // surface rather than how many are listed; a sculpted figure (hands with fingers, hair in clumps, cloth
    // folds) needs well over 64. The bound that matters is the 1024 shapes after mirror and repeat, below.
    if (!Payload->TryGetArrayField(TEXT("shapes"), Items) || !Items || Items->Num() == 0 || Items->Num() > 256)
    {
        return TEXT("shapes must list 1 to 256 shapes, each {type: sphere|ellipsoid|box|capsule|cylinder|torus|cone, ...}.");
    }
    TArray<FTransform> Authored;
    for (int32 Index = 0; Index < Items->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject>* Obj = nullptr;
        if (!(*Items)[Index].IsValid() || !(*Items)[Index]->TryGetObject(Obj) || !Obj || !Obj->IsValid())
        {
            return FString::Printf(TEXT("shapes[%d] is not an object."), Index);
        }
        const FString TypeName = GetJsonStringField(*Obj, TEXT("type")).ToLower();
        const EShape* Type = Types.Find(TypeName);
        const EOp* Op = Ops.Find(GetJsonStringField(*Obj, TEXT("operation"), TEXT("union")).ToLower());
        if (!Type || !Op)
        {
            return FString::Printf(TEXT("shapes[%d] needs type sphere, ellipsoid, box, capsule, cylinder, torus or cone, and operation union, subtract or intersect."), Index);
        }
        TArray<FString> Read;
        Reads[TypeName].ParseIntoArray(Read, TEXT(", "));
        if (const FString* Unread = Sizes.FindByPredicate([&](const FString& Size) { return (*Obj)->HasField(Size) && !Read.Contains(Size); }))
        {
            return FString::Printf(TEXT("shapes[%d] is a %s, which does not read %s; a %s reads %s."), Index, *TypeName, **Unread, *TypeName, *Reads[TypeName]);
        }
        if (Index == 0 && *Op != EOp::Union)
        {
            return TEXT("shapes[0] is the base the others apply to, so its operation must be union.");
        }
        McpGeometrySdf::FShape S;
        S.Type = *Type;
        S.Op = *Op;
        S.Frame = FTransform(ExtractRotatorField(*Obj, TEXT("rotation"), FRotator::ZeroRotator).Quaternion(),
                             ExtractVectorField(*Obj, TEXT("center"), FVector::ZeroVector));
        S.Radius = GetJsonNumberField(*Obj, TEXT("radius"), 50.0);
        S.TopRadius = GetJsonNumberField(*Obj, TEXT("topRadius"), 0.0);
        S.Length = GetJsonNumberField(*Obj, TEXT("length"), 100.0);
        S.Rounding = FMath::Max(0.0, GetJsonNumberField(*Obj, TEXT("rounding"), 0.0));
        S.Thickness = GetJsonNumberField(*Obj, TEXT("thickness"), 10.0);
        S.Blend = FMath::Max(0.0, GetJsonNumberField(*Obj, TEXT("blend"), 0.0));
        S.MaterialId = FMath::Clamp(GetJsonIntField(*Obj, TEXT("materialId"), 0), 0, 63);
        S.Radii = ExtractVectorField(*Obj, TEXT("radii"), FVector(S.Radius));
        S.Extent = ExtractVectorField(*Obj, TEXT("extent"), FVector(S.Radius));
        if (S.Radius <= 0.0 || S.TopRadius < 0.0 || S.Length < 0.0 || S.Thickness <= 0.0 || S.Radii.GetMin() <= 0.0 || S.Extent.GetMin() <= 0.0)
        {
            return FString::Printf(TEXT("shapes[%d] needs positive sizes (radius, radii, extent, thickness; length and topRadius 0 or more)."), Index);
        }
        S.Source = Index;
        S.Reach = McpGeometrySdf::BoundRadius(S);
        FString CopyError;
        if (!McpGeometrySdf::ExpandCopies(*Obj, S, Index, Authored, Out, CopyError))
        {
            return FString::Printf(TEXT("shapes[%d]: %s"), Index, *CopyError);
        }
        if (Out.Num() > 1024)
        {
            return TEXT("repeat and mirror copies come to more than 1024 shapes; split the part into two meshes.");
        }
    }
    return FString();
}

// Which shapes[] entry decides the surface at Pt: copies count as the shape that made them.
int32 SourceOwner(const TArray<McpGeometrySdf::FShape>& Shapes, const FVector3d& Pt)
{
    return Shapes[McpGeometrySdf::FieldOwner(Shapes, Pt)].Source;
}

// Splits every edge whose ends belong to different shapes at the point where ownership
// changes (bisection along the edge), so the part boundary runs through those points as a
// smooth line instead of stepping from whole triangle to whole triangle.
void SplitAtPartBoundaries(UE::Geometry::FDynamicMesh3& Mesh, const TArray<McpGeometrySdf::FShape>& Shapes)
{
    TArray<int32> Crossing;
    for (const int32 Eid : Mesh.EdgeIndicesItr())
    {
        const UE::Geometry::FIndex2i V = Mesh.GetEdgeV(Eid);
        if (SourceOwner(Shapes, Mesh.GetVertex(V.A)) != SourceOwner(Shapes, Mesh.GetVertex(V.B))) Crossing.Add(Eid);
    }
    // Splitting an edge leaves the other listed edges' ends untouched, so each is split once, end to end.
    for (const int32 Eid : Crossing)
    {
        const UE::Geometry::FIndex2i V = Mesh.GetEdgeV(Eid);
        const FVector3d A = Mesh.GetVertex(V.A);
        const FVector3d B = Mesh.GetVertex(V.B);
        const int32 OwnerA = SourceOwner(Shapes, A);
        double Lo = 0.0, Hi = 1.0;
        for (int32 Step = 0; Step < 8; ++Step)
        {
            const double Mid = 0.5 * (Lo + Hi);
            if (SourceOwner(Shapes, FMath::Lerp(A, B, Mid)) == OwnerA) Lo = Mid;
            else Hi = Mid;
        }
        UE::Geometry::FDynamicMesh3::FEdgeSplitInfo Info;
        Mesh.SplitEdge(Eid, Info, 0.5 * (Lo + Hi));
    }
}

// Each triangle belongs to the shapes[] entry that decides the surface at its centre (a copy
// counts as its author): polygroup index+1 and that shape's materialId, so a later edit or a
// material slot can pick out a part.
void AssignParts(UE::Geometry::FDynamicMesh3& Mesh, const TArray<McpGeometrySdf::FShape>& Shapes, int32 Authored, TArray<int32>& OutTriangles)
{
    SplitAtPartBoundaries(Mesh, Shapes);
    Mesh.EnableTriangleGroups();
    Mesh.EnableAttributes();
    Mesh.Attributes()->EnableMaterialID();
    UE::Geometry::FDynamicMeshMaterialAttribute* MaterialIds = Mesh.Attributes()->GetMaterialID();
    OutTriangles.SetNumZeroed(Authored);
    for (const int32 Tid : Mesh.TriangleIndicesItr())
    {
        const McpGeometrySdf::FShape& Owner = Shapes[McpGeometrySdf::FieldOwner(Shapes, Mesh.GetTriCentroid(Tid))];
        Mesh.SetTriangleGroup(Tid, Owner.Source + 1);
        MaterialIds->SetValue(Tid, Owner.MaterialId);
        ++OutTriangles[Owner.Source];
    }
}
} // namespace

bool HandleCreateSdf(UEngineWireSubsystem* Self, const FString& RequestId,
                     const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    using McpGeometrySdf::FShape;
    using McpGeometrySdf::EOp;
    TArray<FShape> Shapes;
    const FString ShapeError = ReadShapes(Payload, Shapes);
    if (!ShapeError.IsEmpty())
    {
        Self->SendAutomationError(Socket, RequestId, ShapeError, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const int32 Resolution = FMath::Clamp(GetJsonIntField(Payload, TEXT("resolution"), 128), 16, 256);
    // Memory now; the triangle count is only known once the surface is meshed.
    if (!GuardMeshBudget(Self, RequestId, Socket, 0, TEXT("SDF meshing"))) return true;

    // Only unions add volume; subtract and intersect shapes stay inside these bounds. Each union adds the
    // corners of its own box, grown by its blend and turned by its frame: a cube of its reach round the
    // centre made one tall thin part (a 400 cm post) widen the grid by 800 cm and coarsen every cell.
    UE::Geometry::FAxisAlignedBox3d Bounds = UE::Geometry::FAxisAlignedBox3d::Empty();
    for (const FShape& S : Shapes)
    {
        if (S.Op != EOp::Union) continue;
        const FVector3d Half = McpGeometrySdf::LocalHalfSize(S) + FVector3d(S.Blend);
        for (int32 Corner = 0; Corner < 8; ++Corner)
        {
            const FVector3d Local((Corner & 1) ? Half.X : -Half.X, (Corner & 2) ? Half.Y : -Half.Y, (Corner & 4) ? Half.Z : -Half.Z);
            Bounds.Contain(S.Frame.TransformPosition(Local));
        }
    }
    if (!FMath::IsFinite(Bounds.MaxDim()) || Bounds.MaxDim() > MAX_DIMENSION)
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(
            TEXT("The shapes span more than %.0f units; keep sizes, centers and blends within that."), MAX_DIMENSION), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    UE::Geometry::FMarchingCubes Cubes;
    Cubes.CubeSize = Bounds.MaxDim() / Resolution;
    Bounds.Expand(2.0 * Cubes.CubeSize);
    Cubes.Bounds = Bounds;
    Cubes.IsoValue = 0.0;
    Cubes.RootMode = UE::Geometry::ERootfindingModes::Bisection;
    Cubes.RootModeSteps = 6;
    Cubes.bParallelCompute = true;
    // Engine convention (Implicit/Morphology.h): positive inside, so the field is negated.
    Cubes.Implicit = [&Shapes](UE::Math::TVector<double> Pt) { return -McpGeometrySdf::FieldDistance(Shapes, Pt); };
    Cubes.Generate();
    UE::Geometry::FDynamicMesh3 Mesh(&Cubes);
    Cubes.Implicit = nullptr;
    if (Mesh.TriangleCount() == 0)
    {
        // Nothing meshed. Either every union is thinner than the grid samples (a cord, a flag, a wire on a wide
        // span), or subtract and intersect shapes removed it all; blaming a subtract when there was none left the
        // caller nothing to change.
        double Thickest = 0.0;
        bool bHasCut = false;
        for (const FShape& S : Shapes)
        {
            if (S.Op == EOp::Union) Thickest = FMath::Max(Thickest, McpGeometrySdf::ThinnestSize(S));
            else bHasCut = true;
        }
        const FString Why = Thickest < 2.0 * Cubes.CubeSize
            ? FString::Printf(TEXT("The shapes mesh to nothing: the thickest is %.1f cm across, under two %.1f cm grid cells (a %.0f cm span at "
                                   "resolution %d), so the surface falls between the samples. Thicken the parts, raise resolution (at most 256) or "
                                   "build a long, thin piece from a shorter span."), Thickest, Cubes.CubeSize, Bounds.MaxDim(), Resolution)
            : FString(bHasCut ? TEXT("The shapes enclose no volume: the subtract and intersect shapes removed everything.")
                              : TEXT("The shapes enclose no volume."));
        Self->SendAutomationError(Socket, RequestId, Why, TEXT("SDF_EMPTY"));
        return true;
    }
    if (!GuardMeshBudget(Self, RequestId, Socket, Mesh.TriangleCount(), TEXT("SDF meshing at this resolution"))) return true;
    const int32 Authored = Shapes.Last().Source + 1;
    TArray<int32> PartTriangles;
    AssignParts(Mesh, Shapes, Authored, PartTriangles);
    const int32 VertexCount = Mesh.VertexCount();
    const int32 TriangleCount = Mesh.TriangleCount();
    UDynamicMesh* DynMesh = NewObject<UDynamicMesh>(GetTransientPackage());
    DynMesh->SetMesh(MoveTemp(Mesh));
    UGeometryScriptLibrary_MeshNormalsFunctions::SetPerVertexNormals(DynMesh, nullptr);

    TSharedPtr<FJsonObject> Result;
    AActor* NewActor = SpawnPrimitiveOrReply(Self, RequestId, Socket, Payload, TEXT("GeneratedSdf"), DynMesh, Result);
    if (!NewActor) return true;
    TArray<TSharedPtr<FJsonValue>> Parts;
    TArray<FString> Lost[2]; // the shapes no triangle came of: those that join, and those that cut
    TArray<int32> CopyCounts;
    CopyCounts.SetNumZeroed(Authored);
    for (const FShape& S : Shapes)
    {
        ++CopyCounts[S.Source];
    }
    for (int32 Index = 0; Index < Authored; ++Index)
    {
        const FShape* First = Shapes.FindByPredicate([Index](const FShape& S) { return S.Source == Index; });
        TSharedPtr<FJsonObject> Part = MakeShared<FJsonObject>();
        Part->SetNumberField(TEXT("shape"), Index);
        Part->SetNumberField(TEXT("groupId"), Index + 1);
        Part->SetNumberField(TEXT("materialId"), First ? First->MaterialId : 0);
        Part->SetNumberField(TEXT("triangles"), PartTriangles[Index]);
        if (CopyCounts[Index] > 1)
        {
            Part->SetNumberField(TEXT("copies"), CopyCounts[Index]);
        }
        const double Thinnest = First ? McpGeometrySdf::ThinnestSize(*First) : 0.0;
        if (First && First->Op == EOp::Union && Thinnest < 2.0 * Cubes.CubeSize)
        {
            // A thin strip on a broad face still meshes (thousands of triangles), only raggedly; only a part
            // that formed almost nothing is lost.
            const TCHAR* Outcome = PartTriangles[Index] < 24 ? TEXT("it meshed to almost nothing")
                                                             : TEXT("its surface can come out ragged or patchy");
            Part->SetStringField(TEXT("warning"), FString::Printf(TEXT("%.1f cm across, under two %.1f cm cells: %s. Raise resolution or thicken it."), Thinnest, Cubes.CubeSize, Outcome));
        }
        if (PartTriangles[Index] == 0)
        {
            Lost[First && First->Op != EOp::Union].Add(FString::FromInt(Index));
        }
        Parts.Add(MakeShared<FJsonValueObject>(Part));
    }
    // An eye sunk a finger's breadth into a whale: its count of 0 stood in parts alone, and the material that was made for it
    // was refused two calls later, as if the simplifying between had lost it.
    for (const bool bCut : {false, true})
    {
        if (Lost[bCut].Num() > 0)
        {
            McpHandlerUtils::AppendWarning(Result, TEXT("shapes [") + FString::Join(Lost[bCut], TEXT(", ")) + (bCut
                ? TEXT("] cut nothing: they meet no surface of the others.")
                : TEXT("] are nowhere on the mesh, wholly inside the others or between the grid's samples: their materialId gets no triangle of them. Move them out, enlarge them or raise resolution.")));
        }
    }
    Result->SetArrayField(TEXT("parts"), Parts);
    Result->SetNumberField(TEXT("resolution"), Resolution);
    Result->SetNumberField(TEXT("cellSize"), Cubes.CubeSize);
    Result->SetNumberField(TEXT("vertexCount"), VertexCount);
    Result->SetNumberField(TEXT("triangleCount"), TriangleCount);
    Self->SendAutomationResponse(Socket, RequestId, true, Authored == Shapes.Num()
        ? FString::Printf(TEXT("SDF mesh created from %d shapes"), Authored)
        : FString::Printf(TEXT("SDF mesh created from %d shapes (%d with repeat and mirror copies)"), Authored, Shapes.Num()), Result);
    return true;
}
} // namespace McpGeometryHandlers

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
