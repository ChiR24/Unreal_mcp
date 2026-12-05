// Copyright (c) 2025 EngineWire Contributors
//
// build_environment audit_terrain: a landscape region judged, writing nothing. Its slopes (a histogram and the share a
// character can walk), whether it drains, and the rules asked: pads flat at their floor, paths under their grade, and
// places that must be walkable to from one another without a step steeper than a grade. pass when every rule holds,
// fail when one does not, inconclusive when one lies outside the region or none was asked.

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
// reach [{from {x, y}, to {x, y}, maxGrade}] in cells.
bool ReadReach(const TSharedPtr<FJsonObject>& Payload, const FTerrainRegion& Region, TArray<McpTerrainCompile::FReach>& Out, FString& OutError)
{
    const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
    if (!Payload->TryGetArrayField(TEXT("reach"), Entries))
    {
        return true;
    }
    for (int32 Index = 0; Index < Entries->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject> Entry = (*Entries)[Index]->AsObject();
        const TSharedPtr<FJsonObject>*From = nullptr, *To = nullptr;
        FVector A(0.0, 0.0, Region.ToWorld(0.0, 0.0, 0.0).Z), B = A;
        McpTerrainCompile::FReach Reach;
        if (!Entry.IsValid() || !Entry->TryGetObjectField(TEXT("from"), From) || !Entry->TryGetObjectField(TEXT("to"), To) || !(*From)->TryGetNumberField(TEXT("x"), A.X) ||
            !(*From)->TryGetNumberField(TEXT("y"), A.Y) || !(*To)->TryGetNumberField(TEXT("x"), B.X) || !(*To)->TryGetNumberField(TEXT("y"), B.Y))
        {
            OutError = FString::Printf(TEXT("reach[%d] needs from {x, y} and to {x, y}."), Index);
            return false;
        }
        Entry->TryGetNumberField(TEXT("maxGrade"), Reach.MaxGrade);
        if (Reach.MaxGrade <= 0.0)
        {
            OutError = FString::Printf(TEXT("reach[%d].maxGrade must be above 0."), Index);
            return false;
        }
        Reach.From = Region.ToCell(A);
        Reach.To = Region.ToCell(B);
        Out.Add(Reach);
    }
    return true;
}
} // namespace

bool HandleAuditTerrain(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Start = FPlatformTime::Seconds();
    FTerrainRegion Region;
    if (!ResolveRegion(Bridge, RequestId, Payload, Socket, Region))
    {
        return true;
    }
    const McpTerrainErosion::FGrid Grid = ReadGrid(Region);
    McpTerrainCompile::FAuditSpec Rules;
    FString Error;
    // A pad with no z is judged on its own mean: flat, at whatever floor it has.
    if (!ReadPads(Payload, Region, nullptr, Rules.Pads, Rules.PadHeightGiven, Error) || !ReadLines(Payload, TEXT("paths"), Region, false, 4.0 * FMath::Abs(Region.Scale.X), Rules.Paths, Error) ||
        !ReadReach(Payload, Region, Rules.Reach, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    Rules.PadToleranceCm = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("padToleranceCm"), 2.0));
    Rules.WalkableDeg = FMath::Clamp(GetJsonNumberField(Payload, TEXT("walkableSlopeDeg"), 44.765), 0.0, 90.0);
    Rules.bRequireDrainage = GetJsonBoolField(Payload, TEXT("requireDrainage"), false);
    Rules.QuantumCm = Region.QuantumCm();
    const TSharedPtr<FJsonObject>* TileMap = nullptr;
    Rules.bTiles = Payload->TryGetObjectField(TEXT("tileMap"), TileMap) && TileMap;
    if (Rules.bTiles && !ReadTileMap(*TileMap, Region, Rules.Tiles, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    Rules.TileToleranceCm = TileTolerance(Payload, Rules.Tiles);
    const McpTerrainCompile::FAudit Audit = McpTerrainCompile::Audit(Grid, Rules);
    TSharedPtr<FJsonObject> Result = AuditJson(Audit, Rules, Region);
    Result->SetStringField(TEXT("landscapeName"), Region.Landscape->GetActorLabel());
    Result->SetNumberField(TEXT("cells"), Grid.Num());
    Result->SetNumberField(TEXT("seconds"), McpRoundTo(FPlatformTime::Seconds() - Start, 100.0));
    const FString Verdict = Result->GetStringField(TEXT("verdict"));
    const FString Message = FString::Printf(TEXT("Audited %d vertices of '%s': %.0f%% walkable (at most %.1f degrees), steepest %.1f degrees, %s; %d rule(s) broken, %d undecided: verdict %s."),
                                            Grid.Num(), *Region.Landscape->GetActorLabel(), Audit.WalkableShare * 100.0, Rules.WalkableDeg, Audit.MaxSlopeDeg,
                                            Audit.Undrained == 0 ? TEXT("drains") : *FString::Printf(TEXT("%d cell(s) drain nowhere"), Audit.Undrained), Audit.Failed,
                                            Audit.Inconclusive, *Verdict);
    Bridge.SendAutomationResponse(Socket, RequestId, true, Message, Result);
    return true;
}
} // namespace McpTerrainCompiling
