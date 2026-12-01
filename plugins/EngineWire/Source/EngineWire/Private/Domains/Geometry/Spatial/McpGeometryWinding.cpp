// Copyright (c) 2025 EngineWire Contributors

// winding_number: inside/outside of points against a mesh by the fast winding number (Barill et al. 2018), with the
// exact sum beside it on request.

#include "Domains/Geometry/McpGeometryHandlers.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "Hash/CityHash.h"

namespace McpGeometryHandlers
{
namespace
{
/** The tree for a mesh, kept by its content (positions and triangles), so a client that sends many points in batches
 *  pays for one build: a reply holds about a thousand points, and a 400k-triangle tree takes half a second. Keyed by
 *  content rather than actor, nothing goes stale when a mesh is edited. Game thread only. */
TSharedPtr<const McpSpatial::FWindingNumber> CachedTree(const McpSpatial::FMesh& Mesh, bool& bOutBuilt)
{
    struct FEntry
    {
        uint64 Key = 0;
        int32 Vertices = 0;
        int32 Triangles = 0;
        TSharedPtr<McpSpatial::FWindingNumber> Tree;
    };
    static TArray<FEntry> Cache; // most recent last
    constexpr int32 MaxEntries = 4;
    const uint64 Key = CityHash128to64({CityHash64(reinterpret_cast<const char*>(Mesh.Positions.GetData()), Mesh.Positions.Num() * sizeof(FVector3d)),
                                        CityHash64(reinterpret_cast<const char*>(Mesh.Indices.GetData()), Mesh.Indices.Num() * sizeof(int32))});
    for (int32 I = 0; I < Cache.Num(); ++I)
    {
        if (Cache[I].Key == Key && Cache[I].Vertices == Mesh.Positions.Num() && Cache[I].Triangles == Mesh.NumTriangles())
        {
            FEntry Hit = MoveTemp(Cache[I]);
            Cache.RemoveAt(I);
            Cache.Add(MoveTemp(Hit));
            bOutBuilt = false;
            return Cache.Last().Tree;
        }
    }
    FEntry Entry;
    Entry.Key = Key;
    Entry.Vertices = Mesh.Positions.Num();
    Entry.Triangles = Mesh.NumTriangles();
    Entry.Tree = MakeShared<McpSpatial::FWindingNumber>();
    bOutBuilt = true;
    if (!Entry.Tree->Build(Mesh.Positions, Mesh.Indices)) return nullptr;
    if (Cache.Num() >= MaxEntries) Cache.RemoveAt(0);
    Cache.Add(MoveTemp(Entry));
    return Cache.Last().Tree;
}
} // namespace

bool HandleWindingNumber(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                         TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const TArray<TSharedPtr<FJsonValue>>* PointValues = nullptr;
    if (!Payload->TryGetArrayField(TEXT("points"), PointValues) || !PointValues || PointValues->Num() == 0)
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("points needs at least one {x, y, z} (world space)."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    // A reply is sent whole up to the gateway's budget and the call's own input rides along with any page of it, so a
    // call takes up to a thousand points (about 45k characters of results with exact) and more go in batches.
    constexpr int32 MaxPoints = 1000;
    if (PointValues->Num() > MaxPoints)
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("points holds %d; send at most %d a call (the tree is kept between calls, so batches cost only the query)."), PointValues->Num(), MaxPoints), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    TArray<FVector3d> Points;
    for (int32 I = 0; I < PointValues->Num(); ++I)
    {
        FVector3d P;
        if (!ReadPointValue((*PointValues)[I], P))
        {
            Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("points[%d] is not an {x, y, z} of finite numbers."), I), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        Points.Add(P);
    }
    McpSpatial::FMesh Mesh;
    FString Name;
    if (!McpSpatialMeshes::ReadTargetMesh(Self, RequestId, Socket, Payload, Mesh, Name, false)) return true;
    double Threshold = 0.5;
    Payload->TryGetNumberField(TEXT("threshold"), Threshold);
    const bool bExact = GetJsonBoolField(Payload, TEXT("exact"), false);

    const double BuildStart = FPlatformTime::Seconds();
    bool bBuilt = false;
    const TSharedPtr<const McpSpatial::FWindingNumber> TreePtr = CachedTree(Mesh, bBuilt);
    if (!TreePtr)
    {
        // The mesh was read whole (every index names a position), so only the tree's allocation can have failed.
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The winding-number tree for %s could not be allocated."), *Name), TEXT("OUT_OF_MEMORY"));
        return true;
    }
    const McpSpatial::FWindingNumber& Tree = *TreePtr;
    const double QueryStart = FPlatformTime::Seconds();
    TArray<double> W;
    W.SetNumZeroed(Points.Num());
    Tree.QueryMany(Points, W);
    const double QueryEnd = FPlatformTime::Seconds();

    // One entry per point, in order.
    TArray<TSharedPtr<FJsonValue>> Results;
    Results.Reserve(Points.Num());
    int32 InsideCount = 0;
    double MaxError = 0.0;
    for (int32 I = 0; I < Points.Num(); ++I)
    {
        const bool bIn = FMath::Abs(W[I]) >= Threshold;
        InsideCount += bIn ? 1 : 0;
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("winding"), FMath::RoundToDouble(W[I] * 1e4) / 1e4);
        Row->SetBoolField(TEXT("inside"), bIn);
        if (bExact)
        {
            const double E = Tree.QueryExact(Points[I]);
            MaxError = FMath::Max(MaxError, FMath::Abs(E - W[I]));
            Row->SetNumberField(TEXT("exact"), FMath::RoundToDouble(E * 1e4) / 1e4);
        }
        Results.Add(MakeShared<FJsonValueObject>(Row));
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("mesh"), Name);
    Result->SetNumberField(TEXT("triangles"), Tree.NumTriangles());
    Result->SetNumberField(TEXT("points"), Points.Num());
    Result->SetNumberField(TEXT("insideCount"), InsideCount);
    Result->SetNumberField(TEXT("threshold"), Threshold);
    if (bExact) Result->SetNumberField(TEXT("maxError"), FMath::RoundToDouble(MaxError * 1e6) / 1e6);
    Result->SetArrayField(TEXT("results"), Results);
    Result->SetNumberField(TEXT("buildMs"), McpSpatialMeshes::Rounded((QueryStart - BuildStart) * 1000.0));
    Result->SetBoolField(TEXT("treeReused"), !bBuilt);
    Result->SetNumberField(TEXT("queryMs"), McpSpatialMeshes::Rounded((QueryEnd - QueryStart) * 1000.0));
    Self->SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("%d of %d points inside %s"), InsideCount, Points.Num(), *Name), Result);
    return true;
}
} // namespace McpGeometryHandlers

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
