// McpGeometrySelection.cpp — triangle selections for the face operators.
//
// Extrude/inset/outset/offset_faces/bevel applied to the whole mesh
// because every handler passed an empty FGeometryScriptMeshSelection. An optional
// `triangleIndices` array now limits the operation to those triangles, and an optional
// `region` (see McpGeometryRegion.cpp) picks them by where they are.
#include "Domains/Geometry/McpGeometryHandlers.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

#include "GeometryScript/MeshSelectionFunctions.h"

namespace McpGeometryHandlers
{
// The triangle ids a payload names, by triangleIndices or by region; bOutHasSelection stays false when it names none.
static bool BuildTriangleSelection(UDynamicMesh* Mesh, const TSharedPtr<FJsonObject>& Payload,
                                   FGeometryScriptMeshSelection& OutSelection, bool& bOutHasSelection,
                                   TArray<int32>* OutTriangleIds, FString& OutError, FString& OutCode)
{
    bOutHasSelection = false;
    OutCode = TEXT("INVALID_SELECTION");
    const TArray<TSharedPtr<FJsonValue>>* Indices = nullptr;
    const bool bHasIndices = Payload->TryGetArrayField(TEXT("triangleIndices"), Indices) && Indices->Num() > 0;
    const TSharedPtr<FJsonObject>* Region = nullptr;
    const bool bHasRegion = Payload->TryGetObjectField(TEXT("region"), Region) && Region->IsValid();
    if ((!bHasIndices && Payload->HasField(TEXT("triangleIndices"))) || (!bHasRegion && Payload->HasField(TEXT("region"))))
    {
        OutError = TEXT("An explicit selection cannot be empty or invalid; omit both fields for an unselected operation.");
        return false;
    }
    if (bHasIndices && bHasRegion)
    {
        OutError = TEXT("give either triangleIndices or region to select triangles, not both");
        return false;
    }
    if (!bHasIndices && !bHasRegion)
    {
        return true; // no selection requested: the operator applies to the whole mesh
    }

    TArray<int32> TriangleIds;
    if (bHasRegion)
    {
        if (!ResolveRegionTriangles(Mesh, *Region, TriangleIds, OutError, OutCode)) return false;
    }
    else
    {
        TSet<int32> Seen;
        TriangleIds.Reserve(Indices->Num());
        for (const TSharedPtr<FJsonValue>& Value : *Indices)
        {
            // Above the int32 range the cast below is undefined: refused with the rest.
            if (!Value.IsValid() || Value->Type != EJson::Number || Value->AsNumber() < 0 || Value->AsNumber() > MAX_int32 ||
                Value->AsNumber() != FMath::FloorToDouble(Value->AsNumber()))
            {
                OutError = TEXT("triangleIndices must be non-negative integer triangle ids");
                return false;
            }
            const int32 TriangleId = static_cast<int32>(Value->AsNumber());
            if (!Seen.Contains(TriangleId))
            {
                Seen.Add(TriangleId);
                TriangleIds.Add(TriangleId);
            }
        }
    }
    // The conversion keeps an id the mesh lacks, so such a call went on to a no-op; refused here, naming the ids.
    TArray<FString> Missing;
    for (const int32 TriangleId : TriangleIds)
    {
        if (!Mesh->GetMeshRef().IsTriangle(TriangleId) && Missing.Num() < 5)
        {
            Missing.Add(FString::FromInt(TriangleId));
        }
    }
    if (Missing.Num() > 0)
    {
        OutError = FString::Printf(TEXT("triangleIndices name triangles the mesh does not have (%s); it has %d triangles, ids "
            "as get_mesh_info or a region selection gives them"), *FString::Join(Missing, TEXT(", ")), Mesh->GetTriangleCount());
        return false;
    }
    UGeometryScriptLibrary_MeshSelectionFunctions::ConvertIndexArrayToMeshSelection(
        Mesh, TriangleIds, EGeometryScriptMeshSelectionType::Triangles, OutSelection);
    if (OutSelection.GetNumSelected() == 0)
    {
        OutError = FString::Printf(TEXT("none of the %d triangleIndices exist on the mesh"), TriangleIds.Num());
        return false;
    }
    bOutHasSelection = true;
    if (OutTriangleIds)
    {
        *OutTriangleIds = MoveTemp(TriangleIds);
    }
    return true;
}

bool ReadTriangleSelection(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
                           UDynamicMesh* Mesh, const TSharedPtr<FJsonObject>& Payload,
                           FGeometryScriptMeshSelection& OutSelection, bool& bOutHasSelection, TArray<int32>* OutTriangleIds)
{
    FString Error;
    FString Code;
    if (BuildTriangleSelection(Mesh, Payload, OutSelection, bOutHasSelection, OutTriangleIds, Error, Code)) return true;
    Self->SendAutomationError(Socket, RequestId, Error, Code);
    return false;
}

int32 SelectedTriangleCount(UDynamicMesh* Mesh, const FGeometryScriptMeshSelection& Selection, bool bHasSelection)
{
    return bHasSelection ? Selection.GetNumSelected() : Mesh->GetTriangleCount();
}

bool SelectionHasBoundary(UDynamicMesh* Mesh, const FGeometryScriptMeshSelection& Selection, bool bHasSelection)
{
    bool bBoundary = false;
    Mesh->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& Read)
    {
        TSet<int32> Picked;
        if (bHasSelection)
        {
            Selection.ProcessByTriangleID(Read, [&Picked](int32 Tri) { Picked.Add(Tri); });
        }
        for (const int32 Tri : Read.TriangleIndicesItr())
        {
            if (bBoundary || (bHasSelection && !Picked.Contains(Tri))) continue;
            const UE::Geometry::FIndex3i Edges = Read.GetTriEdges(Tri);
            for (int32 Side = 0; Side < 3 && !bBoundary; ++Side)
            {
                const UE::Geometry::FIndex2i Pair = Read.GetEdgeT(Edges[Side]);
                const int32 Other = Pair.A == Tri ? Pair.B : Pair.A;
                bBoundary = Other == UE::Geometry::FDynamicMesh3::InvalidID || (bHasSelection && !Picked.Contains(Other));
            }
        }
    });
    return bBoundary;
}

double FaceOpDistance(const TSharedPtr<FJsonObject>& Payload, double Default)
{
    return GetJsonNumberField(Payload, TEXT("distance"), GetJsonNumberField(Payload, TEXT("amount"), Default));
}
} // namespace McpGeometryHandlers

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveEmptyTriangleList, "EngineWire.Preservation.EmptyTriangleList", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveEmptyTriangleList::RunTest(const FString&)
{
    auto Body = MakeShared<FJsonObject>();
    UDynamicMesh* Mesh = NewObject<UDynamicMesh>();
    FGeometryScriptMeshSelection Selection;
    FString Why, Code;
    bool bSelected = false;
    TestTrue(TEXT("omission remains legal"), McpGeometryHandlers::BuildTriangleSelection(Mesh, Body, Selection, bSelected, nullptr, Why, Code) && !bSelected);
    Body->SetArrayField(TEXT("triangleIndices"), {});
    TestFalse(TEXT("an empty list is never the entire mesh"), McpGeometryHandlers::BuildTriangleSelection(Mesh, Body, Selection, bSelected, nullptr, Why, Code));
    TestEqual(TEXT("specific refusal"), Code, FString(TEXT("INVALID_SELECTION")));
    return true;
}
#endif
