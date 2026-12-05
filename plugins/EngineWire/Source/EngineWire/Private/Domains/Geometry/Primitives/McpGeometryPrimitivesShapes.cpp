#include "Domains/Geometry/McpGeometryHandlers.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

namespace McpGeometryHandlers
{
bool HandleCreatePipe(UEngineWireSubsystem* Self, const FString& RequestId,
                             const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    double OuterRadius = GetJsonNumberField(Payload, TEXT("outerRadius"), GetJsonNumberField(Payload, TEXT("radius"), 50.0));
    // The inner wall, by default 0.8 of the outer: a fixed 40 cut a 30 cm tube away entirely, and the empty mesh
    // answered "Pipe created".
    double InnerRadius = GetJsonNumberField(Payload, TEXT("innerRadius"), OuterRadius * 0.8);
    double Height = GetJsonNumberField(Payload, TEXT("height"), 100.0);
    if (!(InnerRadius > 0.0 && InnerRadius < OuterRadius))
    {
        Self->SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("innerRadius %s must be above 0 and below the outer radius %s; nothing was created."),
                            *FString::SanitizeFloat(InnerRadius), *FString::SanitizeFloat(OuterRadius)),
            TEXT("INVALID_ARGUMENT"));
        return true;
    }
    int32 RadialSteps = DeclaredSegments(Payload, {TEXT("numSides")}, 24);
    int32 HeightSteps = DeclaredSegments(Payload, {TEXT("heightSegments")}, 1);

    UDynamicMesh* DynMesh = NewObject<UDynamicMesh>(GetTransientPackage());
    FGeometryScriptPrimitiveOptions Options;

    // The outer cylinder, capped so it is a closed solid to bore (local space; the actor transform places it —
    // baking Transform here as well double-placed the mesh). Uncapped, the old engine boolean left an open tube.
    UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendCylinder(
        DynMesh, Options, FTransform::Identity, OuterRadius, Height, RadialSteps, HeightSteps, true,
        EGeometryScriptPrimitiveOriginMode::Base, nullptr);

    // The bore: a cylinder through both caps (half a unit past each, so no face of the cut is coplanar with a cap),
    // subtracted through Manifold, which keeps the tube a closed manifold with its normals, UVs and material.
    UDynamicMesh* InnerMesh = NewObject<UDynamicMesh>(GetTransientPackage());
    UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendCylinder(
        InnerMesh, Options, FTransform(FVector(0.0, 0.0, -0.5)), InnerRadius, Height + 1.0, RadialSteps, HeightSteps, true,
        EGeometryScriptPrimitiveOriginMode::Base, nullptr);
    McpSpatial::FMesh Outer;
    McpSpatial::FMesh Inner;
    DynMesh->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& M) { Outer = McpSpatialMeshes::FromDynamicMesh(M, FTransform::Identity); });
    InnerMesh->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& M) { Inner = McpSpatialMeshes::FromDynamicMesh(M, FTransform::Identity); });
    InnerMesh->MarkAsGarbage(); // read into Inner; the transient mesh is let go now
    FMcpCsgOperand Chain[2];
    Chain[0].Mesh = &Outer;
    Chain[1].Mesh = &Inner;
    Chain[1].Op = McpSpatial::EBoolOp::Difference;
    const FMcpCsgResult Bored = McpRunCsg(Chain);
    if (!Bored.bOk || Bored.Boolean.Mesh.NumTriangles() == 0)
    {
        DynMesh->MarkAsGarbage();
        Self->SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("The pipe's bore could not be cut: %s"), *Bored.Error),
            Bored.ErrorCode.IsEmpty() ? TEXT("BOOLEAN_FAILED") : *Bored.ErrorCode);
        return true;
    }
    DynMesh->EditMesh([&](UE::Geometry::FDynamicMesh3& Out) { McpSpatialMeshes::ToDynamicMesh(Bored.Boolean.Mesh, FTransform::Identity, Out); });

    TSharedPtr<FJsonObject> Result;
    AActor* NewActor = SpawnPrimitiveOrReply(Self, RequestId, Socket, Payload, TEXT("GeneratedPipe"), DynMesh, Result);
    if (!NewActor)
    {
        return true;
    }
    Result->SetNumberField(TEXT("outerRadius"), OuterRadius);
    Result->SetNumberField(TEXT("innerRadius"), InnerRadius);
    Result->SetNumberField(TEXT("height"), Height);
    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("Pipe created"), Result);
    return true;
}

bool HandleCreateRamp(UEngineWireSubsystem* Self, const FString& RequestId,
                             const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    double Width = GetJsonNumberField(Payload, TEXT("width"), 100.0);
    double Length = GetJsonNumberField(Payload, TEXT("length"), 200.0);
    double Height = GetJsonNumberField(Payload, TEXT("height"), 50.0);

    UDynamicMesh* DynMesh = NewObject<UDynamicMesh>(GetTransientPackage());
    FGeometryScriptPrimitiveOptions Options;

    // Create ramp by extruding a right triangle polygon
    TArray<FVector2D> RampPolygon;
    RampPolygon.Add(FVector2D(0, 0));           // Bottom front
    RampPolygon.Add(FVector2D(Length, 0));      // Bottom back
    RampPolygon.Add(FVector2D(Length, Height)); // Top back

    UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendSimpleExtrudePolygon(
        DynMesh, Options, FTransform::Identity, RampPolygon, Width, 0, true,
        EGeometryScriptPrimitiveOriginMode::Base, nullptr);

    TSharedPtr<FJsonObject> Result;
    AActor* NewActor = SpawnPrimitiveOrReply(Self, RequestId, Socket, Payload, TEXT("GeneratedRamp"), DynMesh, Result);
    if (!NewActor)
    {
        return true;
    }
    Result->SetNumberField(TEXT("width"), Width);
    Result->SetNumberField(TEXT("length"), Length);
    Result->SetNumberField(TEXT("height"), Height);
    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("Ramp created"), Result);
    return true;
}

bool HandleRevolve(UEngineWireSubsystem* Self, const FString& RequestId,
                          const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    // The profile runs bottom to top as {radius, height}; it used to be a fixed vase whatever was asked.
    TArray<FVector2D> ProfilePoints;
    const TArray<TSharedPtr<FJsonValue>>* Profile = nullptr;
    if (Payload->TryGetArrayField(TEXT("profile"), Profile))
    {
        for (const TSharedPtr<FJsonValue>& Value : *Profile)
        {
            const TSharedPtr<FJsonObject>* Point = nullptr;
            double Radius = 0.0, Height = 0.0;
            if (!Value.IsValid() || !Value->TryGetObject(Point) || !(*Point)->TryGetNumberField(TEXT("radius"), Radius) ||
                !(*Point)->TryGetNumberField(TEXT("height"), Height) || Radius < 0.0)
            {
                Self->SendAutomationError(Socket, RequestId, TEXT("Each profile point must be {radius, height} with radius 0 or more."), TEXT("INVALID_ARGUMENT"));
                return true;
            }
            ProfilePoints.Add(FVector2D(Radius, Height));
        }
        if (ProfilePoints.Num() < 2)
        {
            Self->SendAutomationError(Socket, RequestId, TEXT("A profile needs at least 2 points."), TEXT("INVALID_ARGUMENT"));
            return true;
        }
    }
    const bool bDefaultProfile = ProfilePoints.Num() == 0;
    if (bDefaultProfile) ProfilePoints = {{10, 0}, {30, 0}, {50, 25}, {50, 75}, {30, 100}, {10, 100}};

    const int32 Steps = FMath::Clamp(GetJsonIntField(Payload, TEXT("steps"), 16), 3, 512);
    // About two triangles per profile segment per step; the profile has no bound of its own.
    if (!GuardMeshBudget(Self, RequestId, Socket, 2LL * Steps * ProfilePoints.Num(), TEXT("Revolve"))) return true;
    FGeometryScriptRevolveOptions RevolveOptions;
    RevolveOptions.RevolveDegrees = FMath::Clamp(GetJsonNumberField(Payload, TEXT("angle"), 360.0), 1.0, 360.0);
    bool bCap = true;
    Payload->TryGetBoolField(TEXT("cap"), bCap);

    UDynamicMesh* DynMesh = NewObject<UDynamicMesh>(GetTransientPackage());
    UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendRevolvePath(
        DynMesh, FGeometryScriptPrimitiveOptions(), FTransform::Identity, ProfilePoints, RevolveOptions, Steps, bCap, nullptr);

    TSharedPtr<FJsonObject> Result;
    if (!SpawnPrimitiveOrReply(Self, RequestId, Socket, Payload, TEXT("GeneratedRevolve"), DynMesh, Result)) return true;
    Result->SetNumberField(TEXT("steps"), Steps);
    Result->SetNumberField(TEXT("profilePoints"), ProfilePoints.Num());
    Result->SetNumberField(TEXT("angle"), RevolveOptions.RevolveDegrees);
    Result->SetBoolField(TEXT("capped"), bCap);
    Result->SetBoolField(TEXT("usedDefaultProfile"), bDefaultProfile);
    Self->SendAutomationResponse(Socket, RequestId, true,
        bDefaultProfile ? TEXT("Revolve created from the built-in vase profile, since no profile was given") : TEXT("Revolve created"), Result);
    return true;
}

} // namespace McpGeometryHandlers

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
