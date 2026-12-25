#include "Domains/Geometry/McpGeometryHandlers.h"
#include "Foundation/McpScopedEditorTransaction.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

namespace McpGeometryHandlers
{
static bool BridgeLoops(UDynamicMesh& Mesh, int32& TrianglesCreated, FString& BridgeStatus)
{
    TrianglesCreated = 0;
    bool bBridgeFailed = false;

#if MCP_HAS_GEOMETRY_CORE_BOUNDARY_LOOPS
    UE::Geometry::FDynamicMesh3 EditMesh(Mesh.GetMeshRef());

    // Find boundary loops using GeometryCore's FMeshBoundaryLoops
    UE::Geometry::FMeshBoundaryLoops BoundaryLoops(&EditMesh, true);

    if (BoundaryLoops.bAborted)
    {
        BridgeStatus = TEXT("Boundary loop computation aborted (mesh topology issue)");
        bBridgeFailed = true;
    }
    else if (BoundaryLoops.GetLoopCount() != 2)
    {
        BridgeStatus = TEXT("Bridge requires exactly two boundary loops. Use fill_holes to cap a boundary.");
        bBridgeFailed = true;
    }
    else
    {
        // The first two boundary loops.
        const int32 LoopIndexA = 0;
        const int32 LoopIndexB = 1;

        const UE::Geometry::FEdgeLoop& LoopA = BoundaryLoops[LoopIndexA];
        const UE::Geometry::FEdgeLoop& LoopB = BoundaryLoops[LoopIndexB];

        const TArray<int32>& VertsA = LoopA.Vertices;
        const TArray<int32>& VertsB = LoopB.Vertices;

        int32 NumVertsA = VertsA.Num();
        int32 NumVertsB = VertsB.Num();

        if (NumVertsA >= 3 && NumVertsA == NumVertsB)
        {
            // Find the closest starting vertex on LoopB to LoopA's first vertex
            FVector3d StartPosA = EditMesh.GetVertex(VertsA[0]);
            int32 BestStartB = 0;
            double BestDist = TNumericLimits<double>::Max();

            for (int32 i = 0; i < NumVertsB; ++i)
            {
                double Dist = FVector3d::DistSquared(StartPosA, EditMesh.GetVertex(VertsB[i]));
                if (Dist < BestDist)
                {
                    BestDist = Dist;
                    BestStartB = i;
                }
            }

            // Create triangle strips between the two loops
            // Traverse the second boundary in reverse so the new faces agree along the seam.
            int32 MaxVerts = FMath::Max(NumVertsA, NumVertsB);

            for (int32 i = 0; i < MaxVerts; ++i)
            {
                // Map indices to actual loop vertices with modular wrap
                int32 iA = i % NumVertsA;
                int32 iA_Next = (i + 1) % NumVertsA;
                int32 iB = (BestStartB + NumVertsB - i) % NumVertsB;
                int32 iB_Next = (BestStartB + NumVertsB - i - 1) % NumVertsB;

                int32 vA0 = VertsA[iA];
                int32 vA1 = VertsA[iA_Next];
                int32 vB0 = VertsB[iB];
                int32 vB1 = VertsB[iB_Next];

                // Create two triangles forming a quad between the loops
                if (vA0 != vA1 && vA1 != vB0 && vB0 != vA0)
                {
                    int32 Result = EditMesh.AppendTriangle(vA1, vA0, vB0);
                    if (Result >= 0) TrianglesCreated++;
                }

                if (vB0 != vA1 && vA1 != vB1 && vB1 != vB0)
                {
                    int32 Result = EditMesh.AppendTriangle(vA1, vB0, vB1);
                    if (Result >= 0) TrianglesCreated++;
                }
            }

            BridgeStatus = FString::Printf(TEXT("Bridged loop %d (%d verts) to loop %d (%d verts), created %d triangles"),
                LoopIndexA, NumVertsA, LoopIndexB, NumVertsB, TrianglesCreated);
            if (TrianglesCreated != 2 * MaxVerts)
            {
                BridgeStatus = TEXT("The mesh refused part of the bridge. Nothing was changed.");
                bBridgeFailed = true;
            }
        }
        else
        {
            BridgeStatus = TEXT("Bridge needs matching loop vertex counts of at least three");
            bBridgeFailed = true;
        }
    }
#else
    BridgeStatus = TEXT("Bridging needs GeometryCore boundary loops, unavailable in this engine.");
    bBridgeFailed = true;
#endif
    if (bBridgeFailed) return false;
#if MCP_HAS_GEOMETRY_CORE_BOUNDARY_LOOPS
    if (!EditMesh.IsClosed()) { BridgeStatus = TEXT("Bridge left an open edge. Nothing was changed."); return false; }
    Mesh.Modify();
    Mesh.SetMesh(MoveTemp(EditMesh));
#endif
    return true;
}

bool HandleBridge(UEngineWireSubsystem* Self, const FString& RequestId,
                         const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));

    const TOptional<FMcpGeometryTarget> Target = ResolveGeometryTarget(Self, RequestId, ActorName, Socket);
    if (!Target) return true;
    auto [TargetActor, DMC, Mesh] = *Target;
    int32 TrisBefore = Mesh->GetTriangleCount();

    int32 TrianglesCreated = 0;
    FString BridgeStatus;
    if (!BridgeLoops(*Mesh, TrianglesCreated, BridgeStatus)) {
        Self->SendAutomationError(Socket, RequestId, BridgeStatus, TEXT("BRIDGE_FAILED"));
        return true;
    }
    int32 TrisAfter = Mesh->GetTriangleCount();
    DMC->NotifyMeshUpdated();

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("actorName"), ActorName);
    Result->SetStringField(TEXT("bridgeStatus"), BridgeStatus);
    Result->SetNumberField(TEXT("trianglesCreated"), TrianglesCreated);
    Result->SetNumberField(TEXT("trianglesBefore"), TrisBefore);
    Result->SetNumberField(TEXT("trianglesAfter"), TrisAfter);
    Self->SendAutomationResponse(Socket, RequestId, true,
        TEXT("Bridge applied"),
        Result);
    return true;
}

bool HandleDuplicateAlongSpline(UEngineWireSubsystem* Self, const FString& RequestId,
                                       const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
    const FString SplineActorName = GetJsonStringField(Payload, TEXT("splineActorName"));
    const int32 Count = GetJsonIntField(Payload, TEXT("count"), 10);
    if (Count < 1 || Count > 100)
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("count must be 1 to 100 (got %d); nothing was duplicated."), Count),
            TEXT("INVALID_ARGUMENT"));
        return true;
    }

    ADynamicMeshActor* SourceActor = FindActorOfClassForMcp<ADynamicMeshActor>(McpHandlerUtils::GetEditorWorld(), ActorName);
    if (!SourceActor)
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Source actor not found: %s"), *ActorName), TEXT("ACTOR_NOT_FOUND"));
        return true;
    }
    USplineComponent* Spline = ResolveGeometrySpline(Self, RequestId, Socket, SplineActorName);
    if (!Spline) return true;
    UEditorActorSubsystem* ActorSS = GEditor->GetEditorSubsystem<UEditorActorSubsystem>();
    if (!ActorSS)
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("EditorActorSubsystem unavailable"), TEXT("EDITOR_SUBSYSTEM_MISSING"));
        return true;
    }

    const float SplineLength = Spline->GetSplineLength();
    TArray<TSharedPtr<FJsonValue>> CreatedActors;
    // One undo step for every copy: each DuplicateActor opened its own.
    const FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Duplicate Along Spline")),
                                                  EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
    for (int32 i = 0; i < Count; ++i)
    {
        const float Distance = SplineLength * (static_cast<float>(i) / FMath::Max(Count - 1, 1));
        AActor* NewActor = ActorSS->DuplicateActor(SourceActor, SourceActor->GetWorld());
        if (!NewActor) continue;
        NewActor->SetActorLocationAndRotation(
            Spline->GetLocationAtDistanceAlongSpline(Distance, ESplineCoordinateSpace::World),
            Spline->GetRotationAtDistanceAlongSpline(Distance, ESplineCoordinateSpace::World));
        NewActor->SetActorLabel(FString::Printf(TEXT("%s_Dup%d"), *ActorName, i));
        CreatedActors.Add(MakeShared<FJsonValueString>(NewActor->GetActorLabel()));
    }

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("sourceActor"), ActorName);
    Result->SetStringField(TEXT("splineActor"), SplineActorName);
    Result->SetNumberField(TEXT("count"), Count);
    Result->SetNumberField(TEXT("splineLength"), SplineLength);
    Result->SetArrayField(TEXT("createdActors"), CreatedActors);
    // The receipt reads the actors a call changed from affectedActors.
    Result->SetArrayField(TEXT("affectedActors"), CreatedActors);
    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("Duplicates created along spline"), Result);
    return true;
}

} // namespace McpGeometryHandlers

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_FULL_GEOMETRY_SCRIPT && MCP_HAS_GEOMETRY_CORE_BOUNDARY_LOOPS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveBridgeLoops, "EngineWire.Preservation.BridgeLoops", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveBridgeLoops::RunTest(const FString&)
{
    UDynamicMesh* Target = NewObject<UDynamicMesh>();
    UE::Geometry::FDynamicMesh3 Mesh;
    for (int32 Z : {0, 1}) {
        Mesh.AppendVertex(FVector3d(0,0,Z)); Mesh.AppendVertex(FVector3d(1,0,Z)); Mesh.AppendVertex(FVector3d(0,1,Z));
    }
    Mesh.AppendTriangle(0,1,2);
    Target->SetMesh(MoveTemp(Mesh));
    FString Why;
    int32 Made = 0;
    TestFalse(TEXT("one loop is not filled"), McpGeometryHandlers::BridgeLoops(*Target, Made, Why));
    TestEqual(TEXT("no partial edit"), Target->GetTriangleCount(), 1);
    UE::Geometry::FDynamicMesh3 Pair(Target->GetMeshRef());
    Pair.AppendTriangle(3,5,4);
    Target->SetMesh(MoveTemp(Pair));
    TestTrue(TEXT("matched loops close"), McpGeometryHandlers::BridgeLoops(*Target, Made, Why));
    TestTrue(TEXT("entire strip committed"), Made == 6 && Target->GetMeshRef().IsClosed() && Target->GetTriangleCount() == 8);
    return true;
}
#endif
