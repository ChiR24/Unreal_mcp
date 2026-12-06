// Copyright (c) 2025 EngineWire Contributors
//
// build_environment compile_city_block: a block split into lots (SplitLots), a kit building compiled on each (its
// footprint the lot less its setback, its storeys drawn between the floors asked), all spawned in one undo step, and
// each one audited as audit_building judges it. Buildings are solved until 25 s have gone; lots left past that are named.

#include "Domains/Environment/Buildings/McpBuilding.h"

#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"

namespace McpBuilding
{
bool HandleCompileCityBlock(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Start = FPlatformTime::Seconds();
    const TSharedPtr<FJsonObject>* BlockField = nullptr;
    FLot Block;
    double Z = 0.0;
    if (Payload->TryGetObjectField(TEXT("block"), BlockField) && BlockField)
    {
        const FVector Centre = ExtractVectorField(*BlockField, TEXT("center"), FVector::ZeroVector);
        const FVector Size = ExtractVectorField(*BlockField, TEXT("size"), FVector::ZeroVector);
        Block.Centre = FVector2D(Centre.X, Centre.Y);
        Block.Half = FVector2D(Size.X, Size.Y) / 2.0;
        Block.Yaw = FMath::DegreesToRadians(GetJsonNumberField(*BlockField, TEXT("yaw"), 0.0));
        Z = Centre.Z;
    }
    McpModuleAssembly::FModuleRequest Kit;
    TArray<FPieceRule> Rules;
    FString Why, Code;
    if (Block.Half.X <= 0.0 || Block.Half.Y <= 0.0)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("block is {center {x, y, z}, size {x, y} in cm, yaw in degrees}, its size above 0."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    if (!ReadKit(Payload, Kit, Rules, Start + 10.0, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why + TEXT("; nothing was built."), Code);
        return true;
    }
    const FVector2D Cell(Kit.Cell.X, Kit.Cell.Y);
    const double Setback = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("setbackCm"), 0.0));
    const double MinSide = FMath::Max(GetJsonNumberField(Payload, TEXT("minLotSideCm"), 3.0 * FMath::Max(Cell.X, Cell.Y)), FMath::Max(Cell.X, Cell.Y) + 2.0 * Setback);
    // Each lot is a building: the lots a block splits into are bounded before any is made, by the smallest a lot can be
    // (a halving stops at maxLotAreaM2, and a piece is never cut under 35% of its length).
    const double MaxLotArea = GetJsonNumberField(Payload, TEXT("maxLotAreaM2"), 400.0) * 10000.0;
    const double MostLots = 4.0 * Block.Half.X * Block.Half.Y / FMath::Max(0.35 * MaxLotArea, 1.0);
    if (MaxLotArea <= 0.0 || MostLots > 1024.0)
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("maxLotAreaM2 is above 0, and a block splits into at most 1024 lots: this one could make "
            "about %.0f. Raise maxLotAreaM2 or build a smaller block."), MostLots), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const TArray<FLot> Lots = SplitLots(Block, MaxLotArea, MinSide,
                                        FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("streetCm"), 0.0)), Kit.In.Seed);
    const FVector Range = ExtractVectorField(Payload, TEXT("floors"), FVector(1.0, 3.0, 0.0));
    const int32 Lowest = FMath::Max(1, FMath::RoundToInt(Range.X)), Highest = FMath::Max(Lowest, FMath::RoundToInt(Range.Y));
    const int32 Roof = FMath::Clamp(GetJsonIntField(Payload, TEXT("roofLayers"), 1), 0, 4);
    const FString Prefix = GetJsonStringField(Payload, TEXT("name"), TEXT("Block"));
    FRandomStream Random(Kit.In.Seed);
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    TArray<TSharedPtr<FJsonValue>> Rows;
    TArray<AActor*> Built;
    int32 Passed = 0, Skipped = 0;
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    {
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile City Block")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        for (int32 Index = 0; Index < Lots.Num(); ++Index)
        {
            const FLot& Lot = Lots[Index];
            const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetNumberField(TEXT("lot"), Index);
            Row->SetObjectField(TEXT("center"), McpHandlerUtils::VectorToJson(FVector(McpRoundTo(Lot.Centre.X, 1.0), McpRoundTo(Lot.Centre.Y, 1.0), Z)));
            Row->SetNumberField(TEXT("areaM2"), McpRoundTo(4.0 * Lot.Half.X * Lot.Half.Y / 10000.0, 10.0));
            const FIntPoint Size(FMath::FloorToInt((2.0 * Lot.Half.X - 2.0 * Setback) / Cell.X), FMath::FloorToInt((2.0 * Lot.Half.Y - 2.0 * Setback) / Cell.Y));
            const int32 Floors = Random.RandRange(Lowest, Highest);
            McpModuleAssembly::FModuleRequest Request = Kit;
            TArray<uint8> Mask;
            Mask.Init(1, FMath::Max(0, Size.X * Size.Y));
            const bool bFits = Size.X >= 1 && Size.Y >= 1 && int64(Size.X) * Size.Y * (Floors + Roof) <= 4096;
            const bool bLate = FPlatformTime::Seconds() > Start + 25.0;
            if (bFits && !bLate)
            {
                Constrain(Request, Rules, Size, Mask, Floors, Roof);
                Request.In.Seed = Kit.In.Seed + Index;
                Request.In.Deadline = FMath::Min(FPlatformTime::Seconds() + 8.0, Start + 25.0);
            }
            const McpModuleKit::FModuleLayout Layout = bFits && !bLate ? McpModuleKit::Solve(Request.In) : McpModuleKit::FModuleLayout();
            // The grid's corner, so its middle sits on the lot's centre, turned with the lot.
            const FQuat Turn(FVector::UpVector, Lot.Yaw);
            const FVector Corner = FVector(Lot.Centre, Z) - Turn.RotateVector(FVector(Size.X * Cell.X, Size.Y * Cell.Y, 0.0) / 2.0);
            AActor* Actor = Layout.bSolved && World ? McpModuleAssembly::SpawnLayout(World, FString::Printf(TEXT("%s_Lot%d"), *Prefix, Index), FTransform(Turn, Corner), Request, Layout.Placed) : nullptr;
            Row->SetStringField(TEXT("status"), !bFits ? TEXT("too_small") : bLate ? TEXT("out_of_time") : !Layout.bSolved ? TEXT("no_solution") : Actor ? TEXT("built") : TEXT("spawn_failed"));
            Skipped += Actor ? 0 : 1;
            if (Actor)
            {
                Actor->SetFolderPath(FName(*FString::Printf(TEXT("Buildings/%s"), *Prefix)));
                Built.Add(Actor);
                Row->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
                Row->SetNumberField(TEXT("floors"), Floors);
            }
            Rows.Add(MakeShared<FJsonValueObject>(Row));
        }
        Transaction.DescribeInto(Result);
    }
    // The proof: every building audited as it stands.
    for (int32 Index = 0, Row = 0; Index < Built.Num(); ++Index)
    {
        while (!Rows[Row]->AsObject()->HasField(TEXT("actorName")))
        {
            ++Row;
        }
        FBuiltLayout Layout;
        const TSharedPtr<FJsonObject> Proof = ReadLayout(Built[Index], Payload, FPlatformTime::Seconds() + 5.0, Layout, Why, Code) ? Audit(World, Built[Index], Layout, Payload) : MakeShared<FJsonObject>();
        const FString Verdict = Proof->HasField(TEXT("verdict")) ? Proof->GetStringField(TEXT("verdict")) : FString(TEXT("not_run"));
        Passed += Verdict == TEXT("pass") ? 1 : 0;
        Rows[Row]->AsObject()->SetStringField(TEXT("verdict"), Verdict);
        Rows[Row++]->AsObject()->SetObjectField(TEXT("proof"), Proof);
    }
    const FString Verdict = Built.Num() > 0 && Passed == Built.Num() ? (Skipped == 0 ? TEXT("pass") : TEXT("inconclusive")) : Built.Num() == 0 ? TEXT("not_run") : TEXT("fail");
    Result->SetStringField(TEXT("verdict"), Verdict);
    Result->SetNumberField(TEXT("lots"), Lots.Num());
    Result->SetNumberField(TEXT("built"), Built.Num());
    Result->SetNumberField(TEXT("passed"), Passed);
    Result->SetArrayField(TEXT("buildings"), Rows);
    Result->SetNumberField(TEXT("seconds"), McpRoundTo(FPlatformTime::Seconds() - Start, 100.0));
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Block '%s': %d lot(s), %d building(s) built, %d passed their audit; verdict %s."),
        *Prefix, Lots.Num(), Built.Num(), Passed, *Verdict), Result);
    return true;
}
} // namespace McpBuilding
