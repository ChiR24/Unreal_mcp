// Copyright (c) 2025 EngineWire Contributors
//
// A landscape region as a height grid in cm, read from and written to the edit layer sculpt writes (McpTerrainRegion.h).

#include "Domains/Landscape/Terrain/McpTerrainRegion.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Dom/JsonObject.h"
#include "Domains/Landscape/McpLandscapeLookup.h"
#include "EngineWireSubsystem.h"
#include "Landscape.h"
#include "LandscapeEdit.h"
#include "LandscapeInfo.h"

namespace McpTerrainCompiling
{
namespace
{
constexpr int64 TerrainMaxCells = 4194304;  // 2048 x 2048, as erode_landscape
} // namespace

McpTerrainCompile::FPoint2 FTerrainRegion::ToCell(const FVector& World) const
{
    // The landscape's own space is a vertex per unit; the region's cells start at its first vertex.
    const FVector Local = Landscape->GetActorTransform().InverseTransformPosition(World);
    return {Local.X - MinX, Local.Y - MinY};
}

double FTerrainRegion::ToCm(const FVector& World) const
{
    return Landscape->GetActorTransform().InverseTransformPosition(World).Z * Scale.Z;
}

FVector FTerrainRegion::ToWorld(double X, double Y, double Cm) const
{
    return Landscape->GetActorTransform().TransformPosition(FVector(MinX + X, MinY + Y, Cm / Scale.Z));
}

bool ResolveRegion(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket,
                   FTerrainRegion& Out)
{
    Out.Landscape = McpLandscapeHandlers::ResolveLandscapeOrReply(Bridge, RequestId, Payload, Socket, &Out.Info);
    if (!Out.Landscape)
    {
        return false;
    }
    Out.Scale = Out.Landscape->GetActorScale3D();
    int32 MinX = 0, MinY = 0, MaxX = 0, MaxY = 0;
    // Grades and radii are measured in cells, so a cell must be square.
    if (!Out.Info->GetLandscapeExtent(MinX, MinY, MaxX, MaxY) || Out.Scale.Z <= 0.0 || !FMath::IsNearlyEqual(FMath::Abs(Out.Scale.X), FMath::Abs(Out.Scale.Y), 0.01 * FMath::Abs(Out.Scale.X)))
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("The landscape has no components, a Z scale of 0 or below, or X and Y scales that differ (its cells must be square)."),
                                   TEXT("INVALID_LANDSCAPE"));
        return false;
    }
    Out.MinX = MinX;
    Out.MinY = MinY;
    Out.MaxX = MaxX;
    Out.MaxY = MaxY;
    const TSharedPtr<FJsonObject>* Region = nullptr;
    if (Payload->TryGetObjectField(TEXT("region"), Region) && Region)
    {
        (*Region)->TryGetNumberField(TEXT("minX"), Out.MinX);
        (*Region)->TryGetNumberField(TEXT("minY"), Out.MinY);
        (*Region)->TryGetNumberField(TEXT("maxX"), Out.MaxX);
        (*Region)->TryGetNumberField(TEXT("maxY"), Out.MaxY);
        if (Out.MinX < MinX || Out.MinY < MinY || Out.MaxX > MaxX || Out.MaxY > MaxY || Out.MaxX - Out.MinX < 4 || Out.MaxY - Out.MinY < 4)
        {
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("region must lie within the landscape's vertices, x %d to %d and y %d to %d, and span 5 or more each way."),
                                                                        MinX, MaxX, MinY, MaxY), TEXT("INVALID_REGION"));
            return false;
        }
    }
    Out.bWhole = Out.MinX == MinX && Out.MinY == MinY && Out.MaxX == MaxX && Out.MaxY == MaxY;
    Out.W = Out.MaxX - Out.MinX + 1;
    Out.H = Out.MaxY - Out.MinY + 1;
    const int64 Cells = static_cast<int64>(Out.W) * Out.H;
    if (Cells > TerrainMaxCells)
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The region has %lld vertices; at most %lld at once: name a smaller region."), Cells, TerrainMaxCells),
                                   TEXT("INVALID_ARGUMENT"));
        return false;
    }
    return true;
}

McpTerrainErosion::FGrid ReadGrid(const FTerrainRegion& Region)
{
    // The edit layer the write goes to: with no layer selected the interface reads the merged surface instead.
    TArray<uint16> Raw;
    Raw.SetNumZeroed(Region.W * Region.H);
    ALandscape* Landscape = Region.Landscape;
    const bool bLayered = MCP_LANDSCAPE_HAS_LAYERS_CONTENT(Landscape);
    const FGuid Selected = Landscape->GetEditingLayer();
    if (bLayered)
    {
        Landscape->SetEditingLayer(McpLandscapeHandlers::LandscapeWriteLayer(Landscape));
    }
    {
        int32 X1 = Region.MinX, Y1 = Region.MinY, X2 = Region.MaxX, Y2 = Region.MaxY;
        FLandscapeEditDataInterface Read(Region.Info);
        Read.GetHeightData(X1, Y1, X2, Y2, Raw.GetData(), 0);
    }
    if (bLayered)
    {
        Landscape->SetEditingLayer(Selected);
    }
    McpTerrainErosion::FGrid Grid;
    Grid.Width = Region.W;
    Grid.Height = Region.H;
    Grid.CellX = FMath::Abs(Region.Scale.X);
    Grid.CellY = FMath::Abs(Region.Scale.Y);
    Grid.Heights.SetNumUninitialized(Raw.Num());
    for (int32 Index = 0; Index < Raw.Num(); ++Index)
    {
        // A raw sample is 32768 at the landscape's own height and 128 to one Z-scale step.
        Grid.Heights[Index] = (static_cast<double>(Raw[Index]) - 32768.0) * Region.QuantumCm();
    }
    return Grid;
}

TArray<uint16> Quantize(const FTerrainRegion& Region, TArray<double>& Heights)
{
    TArray<uint16> Raw;
    Raw.SetNumUninitialized(Heights.Num());
    for (int32 Index = 0; Index < Heights.Num(); ++Index)
    {
        Raw[Index] = static_cast<uint16>(FMath::Clamp(FMath::RoundToDouble(Heights[Index] / Region.QuantumCm() + 32768.0), 0.0, 65535.0));
        Heights[Index] = (static_cast<double>(Raw[Index]) - 32768.0) * Region.QuantumCm();
    }
    return Raw;
}

void WriteRaw(const FTerrainRegion& Region, const TArray<uint16>& Raw, const TCHAR* Title, const TSharedPtr<FJsonObject>& Result)
{
    const McpLandscapeHandlers::FMcpLandscapeEditScope Edit(Region.Landscape, Title, false);
    FLandscapeEditDataInterface Write(Region.Info);
    Write.SetHeightData(Region.MinX, Region.MinY, Region.MaxX, Region.MaxY, Raw.GetData(), Region.W, true);
    Write.Flush();
    Region.Landscape->MarkPackageDirty();
    Edit.DescribeInto(Result);
}
} // namespace McpTerrainCompiling
