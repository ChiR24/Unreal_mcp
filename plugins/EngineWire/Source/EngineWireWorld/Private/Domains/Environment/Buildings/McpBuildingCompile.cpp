// Copyright (c) 2025 EngineWire Contributors
//
// build_environment compile_building: a building from a modular kit over a footprint (McpBuilding.h). Each cell of the
// footprint's storeys must hold a piece, each piece only on its floors and on the edge or inside as asked, the roof
// layers a roof piece or nothing, and nothing outside the footprint; assemble_modules' solver (wave function collapse
// with backtracking) lays it out, it is spawned as one actor in one undo step, and audit_building judges what stands.
// With solid, the pieces are also united into one watertight shell (McpBuildingSolid.cpp) that replaces the kit actor.

#include "Domains/Environment/Buildings/McpBuilding.h"

#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"

namespace McpBuilding
{
bool ReadKit(const TSharedPtr<FJsonObject>& Payload, McpModuleAssembly::FModuleRequest& Out, TArray<FPieceRule>& Rules, double Deadline, FString& Why, FString& Code)
{
    // assemble_modules' reading, on a one-cell grid: the grid is each building's own, set by Constrain.
    const TSharedPtr<FJsonObject> Kit = MakeShared<FJsonObject>(*Payload);
    const TSharedPtr<FJsonObject> One = MakeShared<FJsonObject>();
    One->SetNumberField(TEXT("x"), 1);
    One->SetNumberField(TEXT("y"), 1);
    One->SetNumberField(TEXT("z"), 1);
    Kit->SetObjectField(TEXT("size"), One);
    if (!McpModuleAssembly::ReadRequest(Kit, Out, Why, Code))
    {
        return false;
    }
    // An empty cell must exist: nothing stands outside the footprint.
    Out.EmptyWeight = FMath::Max(Out.EmptyWeight, 1e-3);
    const TArray<TSharedPtr<FJsonValue>>& Modules = Payload->GetArrayField(TEXT("modules"));
    for (int32 Index = 0; Index < Modules.Num(); ++Index)
    {
        const TSharedPtr<FJsonObject> Entry = Modules[Index]->AsObject();
        FPieceRule& Rule = Rules.AddDefaulted_GetRef();
        const TArray<TSharedPtr<FJsonValue>>* Floors = nullptr;
        if (Entry->TryGetArrayField(TEXT("floors"), Floors) && Floors->Num() == 2)
        {
            Rule.Lowest = static_cast<int32>((*Floors)[0]->AsNumber());
            Rule.Highest = static_cast<int32>((*Floors)[1]->AsNumber());
        }
        const FString Place = GetJsonStringField(Entry, TEXT("place"), TEXT("any")).ToLower();
        Rule.Place = Place == TEXT("edge") ? 1 : Place == TEXT("inside") ? 2 : 0;
        if ((Place != TEXT("any") && Rule.Place == 0) || Rule.Lowest < 0 || Rule.Highest < Rule.Lowest)
        {
            Why = FString::Printf(TEXT("modules[%d]: floors is [lowest, highest] from 0, and place any, edge or inside"), Index);
            Code = TEXT("INVALID_ARGUMENT");
            return false;
        }
    }
    return McpModuleAssembly::BuildVariants(Out, Deadline, Why);
}

void Constrain(McpModuleAssembly::FModuleRequest& Request, const TArray<FPieceRule>& Rules, const FIntPoint& Size, const TArray<uint8>& Mask, int32 Floors, int32 Roof)
{
    McpModuleKit::FModuleProblem& In = Request.In;
    In.Size = FIntVector(Size.X, Size.Y, Floors + Roof);
    In.CellPieces.Init(0, In.Size.X * In.Size.Y * In.Size.Z);
    In.Outside.Init(0, In.Size.X * In.Size.Y * In.Size.Z);
    const auto Inside = [&](int32 X, int32 Y) { return X >= 0 && Y >= 0 && X < Size.X && Y < Size.Y && Mask[Y * Size.X + X] != 0; };
    for (int32 Z = 0; Z < In.Size.Z; ++Z)
    {
        for (int32 Y = 0; Y < Size.Y; ++Y)
        {
            for (int32 X = 0; X < Size.X; ++X)
            {
                uint64& Allowed = In.CellPieces[(Z * Size.Y + Y) * Size.X + X];
                const bool bIn = Inside(X, Y);
                In.Outside[(Z * Size.Y + Y) * Size.X + X] = bIn ? 0 : 1;
                const bool bEdge = bIn && (!Inside(X + 1, Y) || !Inside(X - 1, Y) || !Inside(X, Y + 1) || !Inside(X, Y - 1));
                // Outside the footprint, and on the roof layers, a cell may stay empty; a storey cell inside may not.
                Allowed = !bIn || Z >= Floors ? uint64(1) << 63 : 0;
                for (int32 Piece = 0; bIn && Piece < Rules.Num(); ++Piece)
                {
                    const FPieceRule& Rule = Rules[Piece];
                    const int32 Highest = Rule.Highest == MAX_int32 ? Floors - 1 : Rule.Highest;
                    const bool bPlace = Rule.Place == 0 || (Rule.Place == 1) == bEdge;
                    Allowed |= Z >= Rule.Lowest && Z <= Highest && bPlace ? uint64(1) << Piece : 0;
                }
            }
        }
    }
}

bool HandleCompileBuilding(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Start = FPlatformTime::Seconds();
    McpModuleAssembly::FModuleRequest Request;
    TArray<FPieceRule> Rules;
    FString Why, Code;
    const FVector Foot = ExtractVectorField(Payload, TEXT("footprint"), FVector::ZeroVector);
    const FIntPoint Size(FMath::RoundToInt(Foot.X), FMath::RoundToInt(Foot.Y));
    const int32 Floors = GetJsonIntField(Payload, TEXT("floors"), 1), Roof = FMath::Clamp(GetJsonIntField(Payload, TEXT("roofLayers"), 1), 0, 4);
    if (Size.X < 1 || Size.Y < 1 || Floors < 1 || int64(Size.X) * Size.Y * (Floors + Roof) > 4096)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("footprint is {x, y} in cells (1 or more), floors 1 or more, and the building at most 4096 cells with its roof."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    if (!ReadKit(Payload, Request, Rules, Start + 10.0, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why + TEXT("; nothing was built."), Code);
        return true;
    }
    // A footprint other than its rectangle: the cells listed, [x, y] each.
    TArray<uint8> Mask;
    Mask.Init(1, Size.X * Size.Y);
    const TArray<TSharedPtr<FJsonValue>>* Cells = nullptr;
    if (Payload->TryGetArrayField(TEXT("footprintCells"), Cells))
    {
        Mask.Init(0, Size.X * Size.Y);
        for (const TSharedPtr<FJsonValue>& Value : *Cells)
        {
            const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
            const int32 X = Value.IsValid() && Value->TryGetArray(Pair) && Pair->Num() == 2 ? FMath::RoundToInt((*Pair)[0]->AsNumber()) : -1;
            const int32 Y = X >= 0 ? FMath::RoundToInt((*Pair)[1]->AsNumber()) : -1;
            if (X < 0 || Y < 0 || X >= Size.X || Y >= Size.Y)
            {
                Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("footprintCells holds [x, y] pairs inside the %dx%d footprint; one is not."), Size.X, Size.Y), TEXT("INVALID_ARGUMENT"));
                return true;
            }
            Mask[Y * Size.X + X] = 1;
        }
        if (!Mask.Contains(1))
        {
            Bridge.SendAutomationError(Socket, RequestId, TEXT("footprintCells lists no cell: give at least one [x, y]."), TEXT("INVALID_ARGUMENT"));
            return true;
        }
    }
    Constrain(Request, Rules, Size, Mask, Floors, Roof);
    Request.In.Deadline = Start + 20.0;
    const McpModuleKit::FModuleLayout Layout = McpModuleKit::Solve(Request.In);
    if (!Layout.bSolved)
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No building: %s. Every storey cell must hold a piece its floors and place allow: give the kit edge and inside pieces for each floor."), *Layout.Why), TEXT("NO_SOLUTION"));
        return true;
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetNumberField(TEXT("backtracks"), Layout.Backtracks);
    Result->SetNumberField(TEXT("openFaces"), McpModuleKit::OpenFaces(Request.In, Layout.Placed));
    const bool bDry = GetJsonBoolField(Payload, TEXT("dryRun"), false), bSolid = GetJsonBoolField(Payload, TEXT("solid"), false);
    const FString Name = GetJsonStringField(Payload, TEXT("name"), TEXT("Building"));
    const FTransform Where(FRotator(0.0, GetJsonNumberField(Payload, TEXT("yaw"), 0.0), 0.0), ExtractVectorField(Payload, TEXT("location"), FVector::ZeroVector));
    // With solid, the shell is united and checked first, and written before anything is spawned: a kit that cannot make
    // one watertight shell is refused whole (a dry run reports why).
    FKitSolid Solid;
    if (bSolid)
    {
        const FString Path = GetJsonStringField(Payload, TEXT("solidPath"), TEXT("/Game/Buildings/") + Name) + TEXT("/SM_") + Name + TEXT("_Shell");
        Solid = MergeKit(Request, Layout.Placed, Where, Path, !bDry);
        Result->SetObjectField(TEXT("solid"), KitSolidJson(Solid));
        if (!Solid.bOk || (!Solid.bHolds && !bDry))
        {
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The building cannot be made one solid: %s; nothing was built."), *Solid.Why),
                                       Solid.bUnavailable ? TEXT("SOLID_UNAVAILABLE") : TEXT("SOLID_FAILED"));
            return true;
        }
    }
    if (bDry)
    {
        Result->SetStringField(TEXT("verdict"), McpModuleKit::OpenFaces(Request.In, Layout.Placed) == 0 && (!bSolid || Solid.bHolds) ? TEXT("pass") : TEXT("fail"));
        Bridge.SendAutomationResponse(Socket, RequestId, true, TEXT("Solved; nothing was built (dryRun)."), Result);
        return true;
    }
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    AActor* Actor = nullptr;
    FBuiltLayout Built;
    TSharedPtr<FJsonObject> Proof = MakeShared<FJsonObject>();
    {
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Building")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        Actor = World ? McpModuleAssembly::SpawnLayout(World, Name, Where, Request, Layout.Placed) : nullptr;
        // The proof: audit_building on what now stands, read back from the actor's instances.
        if (Actor && ReadLayout(Actor, Payload, Start + 25.0, Built, Why, Code))
        {
            Proof = Audit(World, Actor, Built, Payload);
        }
        else
        {
            Proof->SetStringField(TEXT("verdict"), TEXT("inconclusive"));
            Proof->SetStringField(TEXT("reason"), Why);
        }
        // With solid, the audited kit gives way to its shell, in the same undo step.
        if (Actor && bSolid)
        {
            World->EditorDestroyActor(Actor, true);
            Actor = SpawnShell(World, Solid, Name);
        }
        if (Actor)
        {
            Actor->SetFolderPath(FName(TEXT("Buildings")));
            Transaction.DescribeInto(Result);
        }
    }
    if (!Actor)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("The building was solved but its actor could not be spawned."), TEXT("SPAWN_FAILED"));
        return true;
    }
    const FString Verdict = Proof->HasField(TEXT("verdict")) ? Proof->GetStringField(TEXT("verdict")) : FString(TEXT("inconclusive"));
    Result->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
    Result->SetStringField(TEXT("verdict"), Verdict);
    Result->SetObjectField(TEXT("proof"), Proof);
    Result->SetNumberField(TEXT("seconds"), McpRoundTo(FPlatformTime::Seconds() - Start, 100.0));
    McpHandlerUtils::AddVerification(Result, Actor);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Built '%s': %dx%d cells, %d storey(s) and %d roof layer(s); proof %s."), *Actor->GetActorLabel(), Size.X, Size.Y, Floors, Roof, *Verdict), Result);
    return true;
}
} // namespace McpBuilding
