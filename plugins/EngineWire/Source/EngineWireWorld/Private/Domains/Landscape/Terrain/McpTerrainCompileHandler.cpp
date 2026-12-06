// Copyright (c) 2025 EngineWire Contributors
//
// build_environment compile_terrain: a landscape region shaped from landforms (McpTerrainCompile.h). Peaks, ridges and
// valleys pull the ground towards them, pads are flat plots and paths walkable treads held exactly; noise roughens what
// nothing holds, erosion optionally wears it, the held cells are put back and joined, and what is written is audited
// (audit_terrain's judgement, read back from the landscape) before the reply.

#include "Domains/Landscape/Terrain/McpTerrainRegion.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/PlatformTime.h"
#include "Landscape.h"

namespace McpTerrainCompiling
{
namespace
{
constexpr int32 TerrainErodeSteps = 20;
constexpr double TerrainDropletSeconds = 15.0;

// erosion {fillDepressions, valleys, droplets, talusAngle}: erode_landscape's passes over the shaped ground.
int32 TerrainErode(McpTerrainErosion::FGrid& Grid, const TSharedPtr<FJsonObject>& Erosion, int32 Seed, double Deadline)
{
    const double Valleys = FMath::Clamp(GetJsonNumberField(Erosion, TEXT("valleys"), 0.3), 0.0, 1.0);
    const int32 Droplets = FMath::Clamp(GetJsonIntField(Erosion, TEXT("droplets"), FMath::Min(Grid.Num() / 4, 200000)), 0, 1000000);
    const double Talus = FMath::Clamp(GetJsonNumberField(Erosion, TEXT("talusAngle"), 0.0), 0.0, 80.0);
    if (GetJsonBoolField(Erosion, TEXT("fillDepressions"), true))
    {
        McpTerrainErosion::Fill(Grid);
    }
    const double Wave = Valleys * FMath::Max(Grid.Width * Grid.CellX, Grid.Height * Grid.CellY) / TerrainErodeSteps;
    for (int32 Step = 0; Valleys > 0.0 && Step < TerrainErodeSteps; ++Step)
    {
        McpTerrainErosion::StreamPower(Grid, McpTerrainErosion::Flow(Grid), Wave);
    }
    const int32 Ran = Droplets > 0 ? McpTerrainErosion::Droplets(Grid, Droplets, Seed, Deadline) : 0;
    if (Talus > 0.0)
    {
        McpTerrainErosion::Thermal(Grid, Talus, 10);
    }
    return Ran;
}
} // namespace

bool HandleCompileTerrain(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Start = FPlatformTime::Seconds();
    FTerrainRegion Region;
    if (!ResolveRegion(Bridge, RequestId, Payload, Socket, Region))
    {
        return true;
    }
    const double Cell = FMath::Abs(Region.Scale.X);
    const McpTerrainErosion::FGrid Before = ReadGrid(Region);
    McpTerrainCompile::FSpec Spec;
    Spec.Width = Region.W;
    Spec.Height = Region.H;
    Spec.CellCm = Cell;
    double FromZ = 0.0;
    const bool bFlat = Payload->TryGetNumberField(TEXT("fromZ"), FromZ);
    const FVector Corner = Region.ToWorld(0.0, 0.0, 0.0);
    Spec.BaseCm = bFlat ? Region.ToCm(FVector(Corner.X, Corner.Y, FromZ)) : 0.0;
    Spec.Start = bFlat ? TArray<double>() : Before.Heights;
    Spec.Border = Before.Heights; // a held border joins the ground round the region, even when the rest starts at fromZ
    Spec.bHoldBorder = GetJsonBoolField(Payload, TEXT("holdBorder"), !Region.bWhole);
    Spec.RoughnessCm = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("roughnessCm"), 0.0));
    Spec.FeatureCells = FMath::Max(2.0, GetJsonNumberField(Payload, TEXT("featureCm"), 40.0 * Cell) / Cell);
    Spec.BlendCells = FMath::Max(1.0, GetJsonNumberField(Payload, TEXT("blendCm"), 6.0 * Cell) / Cell);
    Spec.Seed = GetJsonIntField(Payload, TEXT("seed"), 1);
    TArray<bool> PadGiven;
    FString Error;
    if (!ReadPeaks(Payload, Region, Spec.Peaks, Error) || !ReadLines(Payload, TEXT("ridges"), Region, true, 20.0 * Cell, Spec.Ridges, Error) ||
        !ReadLines(Payload, TEXT("valleys"), Region, true, 20.0 * Cell, Spec.Valleys, Error) || !ReadPads(Payload, Region, &Before, Spec.Pads, PadGiven, Error) ||
        !ReadLines(Payload, TEXT("paths"), Region, false, 4.0 * Cell, Spec.Paths, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    // Each cell is shaped by every peak and pad and every segment of every ridge and valley: refused before the solve
    // when that would run past about 10^9 steps (a 2048 x 2048 region takes about 240 landform pieces).
    int64 Pieces = Spec.Peaks.Num() + Spec.Pads.Num();
    for (const McpTerrainCompile::FLine& Line : Spec.Ridges) Pieces += Line.Points.Num() - 1;
    for (const McpTerrainCompile::FLine& Line : Spec.Valleys) Pieces += Line.Points.Num() - 1;
    if (Pieces * static_cast<int64>(Spec.Width) * Spec.Height > 1000000000LL)
    {
        Bridge.SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("%lld landform pieces (peaks, pads and ridge and valley segments) over %d x %d vertices is too much work at once: "
                                 "name a smaller region or fewer pieces (at most %lld here). Nothing was changed."),
                Pieces, Spec.Width, Spec.Height, 1000000000LL / (static_cast<int64>(Spec.Width) * Spec.Height)),
            TEXT("INVALID_ARGUMENT"));
        return true;
    }
    McpTerrainTiles::FTileSpec TileSpec;
    bool bTiles = false;
    if (!ReadTiles(Payload, Region, TileSpec, bTiles, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    if (Spec.Peaks.Num() + Spec.Ridges.Num() + Spec.Valleys.Num() + Spec.Pads.Num() + Spec.Paths.Num() == 0 && Spec.RoughnessCm <= 0.0 && !bFlat && !bTiles)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("Nothing to compile: give tiles, peaks, ridges, valleys, pads, paths, roughnessCm or fromZ."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    // Landform tiles laid first: the ground the membrane is pulled to, the landforms on top.
    const McpTerrainTiles::FTileMap Tiles = bTiles ? McpTerrainTiles::Solve(TileSpec, Spec.Width, Spec.Height, Start + 10.0) : McpTerrainTiles::FTileMap();
    if (bTiles && !Tiles.bSolved)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("The tiles could not be laid: ") + Tiles.Why + TEXT(". Nothing was changed."), TEXT("TILES_UNSOLVED"));
        return true;
    }
    Spec.TileTargets = bTiles ? McpTerrainTiles::Targets(Tiles, Spec.Width, Spec.Height) : TArray<double>();
    Spec.TileWeight = TileSpec.Weight;
    McpTerrainCompile::FSurface Surface = McpTerrainCompile::Shape(Spec);
    const TSharedPtr<FJsonObject>* Erosion = nullptr;
    const bool bErode = Payload->TryGetObjectField(TEXT("erosion"), Erosion) && Erosion && Erosion->IsValid();
    const int32 Droplets = bErode ? TerrainErode(Surface.Grid, *Erosion, Spec.Seed, Start + TerrainDropletSeconds) : 0;
    McpTerrainCompile::Restore(Surface, Spec.BlendCells);
    TArray<double> Heights = Surface.Grid.Heights;
    const TArray<uint16> Raw = Quantize(Region, Heights);
    int32 Changed = 0;
    double Raised = 0.0, Lowered = 0.0;
    for (int32 Index = 0; Index < Heights.Num(); ++Index)
    {
        const double Delta = Heights[Index] - Before.Heights[Index];
        Changed += Delta != 0.0 ? 1 : 0;
        Raised = FMath::Max(Raised, Delta);
        Lowered = FMath::Min(Lowered, Delta);
    }

    const bool bDryRun = GetJsonBoolField(Payload, TEXT("dryRun"), false);
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    if (!bDryRun && Changed > 0)
    {
        WriteRaw(Region, Raw, TEXT("Compile Terrain"), Result);
    }
    // The proof: the rules the terrain was compiled to (every pad at its floor, every path under its grade), judged on
    // the heights read back from the landscape, or on the rounded heights a dry run would write.
    McpTerrainCompile::FAuditSpec Rules;
    Rules.Pads = Spec.Pads;
    Rules.PadHeightGiven.Init(true, Spec.Pads.Num());
    Rules.PadToleranceCm = 0.0;
    Rules.Paths = Spec.Paths;
    Rules.QuantumCm = Region.QuantumCm();
    Rules.bTiles = bTiles;
    Rules.Tiles = Tiles;
    Rules.TileToleranceCm = TileTolerance(Payload, Tiles);
    McpTerrainErosion::FGrid Written = bDryRun ? Before : ReadGrid(Region);
    if (bDryRun)
    {
        Written.Heights = Heights;
    }
    const McpTerrainCompile::FAudit Proof = McpTerrainCompile::Audit(Written, Rules);
    const TSharedPtr<FJsonObject> Area = MakeShared<FJsonObject>();
    Area->SetNumberField(TEXT("minX"), Region.MinX);
    Area->SetNumberField(TEXT("minY"), Region.MinY);
    Area->SetNumberField(TEXT("maxX"), Region.MaxX);
    Area->SetNumberField(TEXT("maxY"), Region.MaxY);
    const FString Verdict = McpTerrainCompiling::Verdict(Proof, Rules);
    Result->SetStringField(TEXT("landscapeName"), Region.Landscape->GetActorLabel());
    Result->SetObjectField(TEXT("region"), Area);
    Result->SetBoolField(TEXT("dryRun"), bDryRun);
    Result->SetNumberField(TEXT("cells"), Heights.Num());
    Result->SetNumberField(TEXT("changedCells"), Changed);
    Result->SetNumberField(TEXT("maxRaisedCm"), McpRoundTo(Raised, 10.0));
    Result->SetNumberField(TEXT("maxLoweredCm"), McpRoundTo(Lowered < 0.0 ? -Lowered : 0.0, 10.0));
    Result->SetNumberField(TEXT("membraneSweeps"), Surface.MembraneSweeps);
    Result->SetBoolField(TEXT("eroded"), bErode);
    Result->SetNumberField(TEXT("dropletsRun"), Droplets);
    Result->SetStringField(TEXT("verdict"), Verdict);
    Result->SetObjectField(TEXT("proof"), AuditJson(Proof, Rules, Region));
    if (bTiles)
    {
        Result->SetObjectField(TEXT("tileMap"), TileMapToJson(Tiles, Region));
    }
    Result->SetNumberField(TEXT("seconds"), McpRoundTo(FPlatformTime::Seconds() - Start, 100.0));
    McpHandlerUtils::AddVerification(Result, Region.Landscape);
    const FString Message = FString::Printf(TEXT("%s %d of %d vertices of '%s' (raised up to %.0f cm, lowered up to %.0f cm): %d pad(s), %d path(s), %d landform(s)%s; verdict %s."),
                                            bDryRun ? TEXT("Would change") : TEXT("Changed"), Changed, Heights.Num(), *Region.Landscape->GetActorLabel(), Raised,
                                            Lowered < 0.0 ? -Lowered : 0.0, Spec.Pads.Num(), Spec.Paths.Num(), Spec.Peaks.Num() + Spec.Ridges.Num() + Spec.Valleys.Num(),
                                            bErode ? TEXT(", eroded") : TEXT(""), *Verdict);
    Bridge.SendAutomationResponse(Socket, RequestId, true, Message, Result);
    return true;
}
} // namespace McpTerrainCompiling
