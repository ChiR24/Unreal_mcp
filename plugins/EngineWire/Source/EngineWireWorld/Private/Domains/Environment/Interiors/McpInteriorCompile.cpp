// Copyright (c) 2025 EngineWire Contributors
//
// build_environment compile_interior (McpInterior.h): the room and its pieces read, the floor pieces laid out by CP-SAT
// with the nav mesh in the loop (McpInteriorSolve.cpp, McpInteriorLoop.cpp), what stands on another annealed onto it with
// the relations it takes part in (McpArrange), all spawned or moved in one undo step, and the proof: audit_interior on
// what stands. A piece is a static mesh sized as asked or an actor already in the level; its front is its +X.

#include "Domains/Environment/Interiors/McpInterior.h"

#include "Components/StaticMeshComponent.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/ControlActor/Relations/McpArrange.h"
#include "Domains/ControlActor/Placement/Room/McpWalkFix.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "HAL/PlatformTime.h"

namespace McpInterior
{
namespace
{
const FName InteriorTag(TEXT("mcp.interior"));

McpArrange::FBody BodyOf(const FAsked& Asked)
{
    McpArrange::FBody Body;
    Body.Shape = Asked.Name;
    Body.Location = Asked.Location;
    Body.Yaw = FMath::DegreesToRadians(Asked.Yaw);
    Body.LocalCenter = Asked.Local.GetCenter();
    Body.Half = Asked.Local.GetExtent();
    Body.Seed = Asked.Location;
    Body.SeedYaw = Body.Yaw;
    return Body;
}
} // namespace

bool HandleCompileInterior(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const auto Fail = [&](const FString& Why, const FString& Code) {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    };
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World) return Fail(TEXT("No level is open to furnish."), TEXT("NO_WORLD"));
    FLayoutSpec Spec;
    TArray<FAsked> Asked;
    FString Why;
    if (!ReadRoom(World, Payload, Spec.Room, Why) || !ReadItems(World, Payload, Asked, Spec.Items, Spec.Hint, Why)) return Fail(Why, TEXT("INVALID_ARGUMENT"));
    TArray<AActor*> Obstacles;
    for (const FString& Name : McpGetStringListField(Payload, TEXT("obstacles"), TEXT("")))
    {
        AActor* Actor = FindActorByNameInWorldForMcp(World, Name, true);
        if (!Actor) return Fail(FString::Printf(TEXT("obstacles names no actor '%s'."), *Name), TEXT("ACTOR_NOT_FOUND"));
        Obstacles.Add(Actor);
        Spec.Obstacles.Add(PieceOf(*Actor).Foot);
    }
    const auto IndexOf = [&Asked](const FString& Name) { return Asked.IndexOfByPredicate([&](const FAsked& One) { return One.Name == Name; }); };
    // Relations among the items: near and facing between floor pieces are the layout's; any touching a piece that stands
    // on another are annealed with it.
    TArray<FString> Texts = McpGetStringListField(Payload, TEXT("relations"), TEXT(""));
    TArray<McpArrange::FGoal> Goals;
    for (const FString& Text : Texts)
    {
        TArray<FString> Words;
        Text.ParseIntoArrayWS(Words);
        const int32 A = Words.Num() >= 3 ? IndexOf(Words[0]) : INDEX_NONE, B = Words.Num() >= 3 ? IndexOf(Words[2]) : INDEX_NONE;
        const FString Kind = Words.Num() >= 3 ? Words[1] : FString();
        const bool bWithin = Words.Num() >= 5 && Words[3] == TEXT("within");
        const double Within = bWithin ? FCString::Atod(*Words[4]) : 100.0; // facing: degrees off its front, 45 unless given
        if (A == INDEX_NONE || B == INDEX_NONE || A == B || (Kind != TEXT("near") && Kind != TEXT("facing")) || (Kind == TEXT("facing") && bWithin && !(Within >= 1.0 && Within <= 90.0)))
        {
            return Fail(FString::Printf(TEXT("relations '%s' is no relation between two items: write A facing B (within 1-90 degrees, 45 unless given) or A near B within 80 (a piece on another takes on in its item)."), *Text), TEXT("INVALID_ARGUMENT"));
        }
        if (Asked[A].Floor != INDEX_NONE && Asked[B].Floor != INDEX_NONE) Spec.Relations.Add({Asked[A].Floor, Asked[B].Floor, Kind, Within, Kind == TEXT("facing") && bWithin ? Within : 45.0, Text});
        else Goals.Add({A, B, Kind, Within});
    }
    for (int32 Index = 0; Index < Asked.Num(); ++Index)
    {
        if (!Asked[Index].On.IsEmpty())
        {
            Goals.Add({Index, IndexOf(Asked[Index].On), TEXT("on"), 0.0});
            Texts.Add(Asked[Index].Name + TEXT(" on ") + Asked[Index].On);
        }
    }
    Spec.Seed = static_cast<int32>(GetJsonNumberField(Payload, TEXT("seed"), 1.0));
    Spec.BudgetSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("budgetSeconds"), 20.0), 0.5, 30.0);
    const int32 Rounds = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("navRounds"), 6.0)), 0, 12);
    FNavCheck Nav;
    FLayout Layout = SolveInEngine(Spec, Asked, Obstacles, Rounds, Nav);
    // navCells "fit": a room that holds only on finer nav cells is laid on them, the level's nav mesh set to them.
    const double AskedWalkway = FMath::Clamp(GetJsonNumberField(Payload, TEXT("walkwayCm"), 60.0), 20.0, 300.0), LevelCell = Spec.Room.Agent.CellSize;
    double Walkway = 0.0, Cell = 0.0;
    FString FitWhy;
    const bool bFit = GetJsonStringField(Payload, TEXT("navCells"), TEXT("keep")) == TEXT("fit") && !GetJsonBoolField(Payload, TEXT("dryRun"), false);
    if (Layout.Outcome == EOutcome::Impossible) Cell = CellThatHolds(Spec, AskedWalkway, Walkway);
    const bool bFitted = bFit && Cell > 0.0 && FitCells(Spec, Cell, AskedWalkway, FitWhy);
    if (bFitted) Layout = SolveInEngine(Spec, Asked, Obstacles, Rounds, Nav);
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetNumberField(TEXT("solveMs"), FMath::RoundToDouble(Layout.Seconds * 1000.0));
    if (Spec.Room.Walls.Num() > 0) Result->SetArrayField(TEXT("roomInsideWalls"), McpHandlerUtils::ToJsonStringArray(Spec.Room.Walls));
    if (Spec.Room.bDoorsFromWalls)
    {
        TArray<TSharedPtr<FJsonValue>> Doors;
        for (const FDoor& Door : Spec.Room.Doors)
        {
            const TSharedPtr<FJsonObject> One = MakeShared<FJsonObject>();
            One->SetArrayField(TEXT("at"), {MakeShared<FJsonValueNumber>(Door.Center.X), MakeShared<FJsonValueNumber>(Door.Center.Y)});
            One->SetNumberField(TEXT("widthCm"), Door.Width);
            Doors.Add(MakeShared<FJsonValueObject>(One));
        }
        Result->SetArrayField(TEXT("roomDoorsFromWalls"), Doors);
    }
    if (Layout.Outcome == EOutcome::Error) return Fail(TEXT("The layout solver failed: ") + Layout.Why, TEXT("SOLVER_FAILED"));
    if (Layout.Outcome != EOutcome::Layout)
    {
        const bool bImpossible = Layout.Outcome == EOutcome::Impossible;
        Result->SetStringField(TEXT("outcome"), bImpossible ? TEXT("impossible") : TEXT("timeout"));
        Result->SetStringField(TEXT("verdict"), TEXT("not_run"));
        Result->SetStringField(TEXT("why"), Layout.Why);
        FString Then = FitWhy.IsEmpty() ? FString() : TEXT(" The level's nav cells could not be set: ") + FitWhy + TEXT(".");
        if (bImpossible)
        {
            TArray<FString> Said;
            for (const FString& Rule : Layout.Conflict) Said.Add(Describe(Spec, Rule));
            Result->SetArrayField(TEXT("conflict"), McpHandlerUtils::ToJsonStringArray(Said));
            Result->SetBoolField(TEXT("minimal"), Layout.bMinimal);
            // The nearest rooms that hold: the cheapest minimal loosenings, each laid and walked on the nav mesh.
            const int32 Count = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("corrections"), 3.0)), 0, 5);
            const double Seconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("correctionSeconds"), FMath::Min(60.0, 3.0 * Spec.BudgetSeconds)), 1.0, 120.0);
            TArray<FString> Tried;
            const TArray<FCorrection> Found = Count > 0 ? Correct(Spec, Asked, Obstacles, Rounds, Count, Seconds, &Tried) : TArray<FCorrection>();
            if (Count > 0) CorrectionsReply(*Result, Found, Tried, Asked, Payload);
            if (Found.Num() > 0) Then += FString::Printf(TEXT(" %d correction(s) hold, each laid and walked on the nav mesh; the cheapest: %s. Run its corrections[0].call to lay it."), Found.Num(), *FString::Join(Found[0].Said, TEXT("; ")));
        }
        // Impossible only for the walkway the level's nav cells make: the cell it holds on, and the call that sets it.
        if (Cell > 0.0 && !bFitted)
        {
            const TSharedPtr<FJsonObject> Cells = MakeShared<FJsonObject>(), Call = MakeShared<FJsonObject>();
            Cells->SetNumberField(TEXT("levelCellCm"), Spec.Room.Agent.CellSize);
            Cells->SetNumberField(TEXT("levelWalkwayCm"), FMath::RoundToDouble(Spec.Room.WalkwayCm));
            Cells->SetNumberField(TEXT("cellCm"), Cell);
            Cells->SetNumberField(TEXT("walkwayCm"), FMath::RoundToDouble(Walkway));
            Call->SetStringField(TEXT("tool"), TEXT("manage_ai"));
            Call->SetStringField(TEXT("action"), TEXT("configure_nav_mesh_settings"));
            Call->SetNumberField(TEXT("cellSize"), Cell);
            Cells->SetObjectField(TEXT("fixCall"), Call);
            Result->SetObjectField(TEXT("navCells"), Cells);
            Then += FString::Printf(TEXT(" The level's nav mesh is built on %.0f cm cells, on which its agent needs a %.0f cm walkway; on %g cm cells it needs %.0f cm and these rules hold: run navCells.fixCall, then this call again (or call with navCells fit)."),
                                   Spec.Room.Agent.CellSize, Spec.Room.WalkwayCm, Cell, Walkway);
        }
        Bridge.SendAutomationResponse(Socket, RequestId, true, bImpossible ? TEXT("No such room exists: ") + Layout.Why + TEXT(".") + Then
            : TEXT("No layout found in the budget, and none proved impossible: give a larger budgetSeconds or fewer rules."), Result);
        return true;
    }
    Result->SetBoolField(TEXT("optimal"), Layout.bOptimal);
    Result->SetNumberField(TEXT("softCostCm"), FMath::RoundToDouble(Layout.Objective));
    Result->SetNumberField(TEXT("walkCuts"), Layout.WalkCuts);
    const TSharedPtr<FJsonObject> NavOut = MakeShared<FJsonObject>();
    NavOut->SetNumberField(TEXT("rounds"), Nav.Rounds);
    NavOut->SetNumberField(TEXT("agentRadius"), Nav.AgentRadius);
    NavOut->SetNumberField(TEXT("cellCm"), Spec.Room.Agent.CellSize);
    if (bFitted) NavOut->SetNumberField(TEXT("fittedFromCellCm"), LevelCell); // navCells fit set the level's nav mesh to cellCm
    NavOut->SetNumberField(TEXT("walkwayCm"), FMath::RoundToDouble(Spec.Room.WalkwayCm));
    TArray<TSharedPtr<FJsonValue>> Narrow;
    for (const int32 Door : Nav.NarrowDoors) Narrow.Add(MakeShared<FJsonValueNumber>(Door));
    NavOut->SetArrayField(TEXT("narrowDoors"), Narrow);
    TArray<TSharedPtr<FJsonValue>> ByRound;
    for (const int32 N : Nav.ReachedByRound) ByRound.Add(MakeShared<FJsonValueNumber>(N));
    NavOut->SetArrayField(TEXT("reachedByRound"), ByRound);
    NavOut->SetNumberField(TEXT("buildMs"), FMath::RoundToDouble(Nav.BuildSeconds * 1000.0));
    TArray<FString> Cut;
    for (int32 I = 0; I < Nav.Reached.Num(); ++I)
    {
        if (!Nav.Reached[I]) Cut.Add(Spec.Items[I].Name + TEXT(": ") + Nav.Reasons[I]);
    }
    NavOut->SetArrayField(TEXT("unreached"), McpHandlerUtils::ToJsonStringArray(Cut));
    if (!Nav.Why.IsEmpty()) NavOut->SetStringField(TEXT("why"), Nav.Why);
    Result->SetObjectField(TEXT("navmesh"), NavOut);
    // Floor pieces where the layout put them; the rest annealed onto what they stand on.
    TArray<McpArrange::FBody> Bodies;
    for (FAsked& One : Asked)
    {
        if (One.Floor == INDEX_NONE) continue;
        const FPose& Pose = Layout.Chosen[One.Floor];
        One.Yaw = FMath::RadiansToDegrees(Pose.Foot.Yaw);
        One.Location = LocationAt(One, Pose, Spec.Room.FloorZ);
    }
    for (FAsked& One : Asked) Bodies.Add(BodyOf(One));
    // A piece is set on its base only once the base stands, so a stack is built from the floor up whatever the order asked.
    TArray<bool> Stands;
    for (const FAsked& One : Asked) Stands.Add(One.Floor != INDEX_NONE);
    for (bool bMoved = true; bMoved;)
    {
        bMoved = false;
        for (int32 Index = 0; Index < Asked.Num(); ++Index)
        {
            const int32 Base = Stands[Index] ? INDEX_NONE : IndexOf(Asked[Index].On);
            if (Base == INDEX_NONE || !Stands[Base]) continue;
            const McpBoxSat::FFootprint Under = McpArrange::Footprint(Bodies[Base]);
            Bodies[Index].Location = FVector(Under.Center, McpArrange::Heights(Bodies[Base]).Y);
            Bodies[Index].Seed = Bodies[Index].Location;
            Bodies[Index].bMover = true;
            Stands[Index] = bMoved = true;
        }
    }
    const McpArrange::FSolve Settled = McpArrange::Solve(Bodies, Goals, Spec.Seed, 4000 * FMath::Max(1, Asked.Num() - Spec.Items.Num()), 3.0);
    for (int32 Index = 0; Index < Asked.Num(); ++Index)
    {
        Asked[Index].Location = Bodies[Index].Location;
        Asked[Index].Yaw = FMath::RadiansToDegrees(Bodies[Index].Yaw);
    }

    const bool bDry = GetJsonBoolField(Payload, TEXT("dryRun"), false);
    const FString Folder = GetJsonStringField(Payload, TEXT("folder"), TEXT("Interior"));
    TArray<AActor*> Placed;
    TSet<AActor*> Front;
    TArray<TSharedPtr<FJsonValue>> Rows;
    {
        TOptional<FMcpScopedEditorTransaction> Transaction;
        if (!bDry) Transaction.Emplace(FText::FromString(TEXT("Compile Interior")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        for (const FAsked& One : Asked)
        {
            AActor* Actor = One.Actor;
            if (!bDry && !Actor)
            {
                // A piece laid before under this name is laid again rather than doubled.
                for (TActorIterator<AStaticMeshActor> It(World); It && !Actor; ++It)
                {
                    if (It->Tags.Contains(InteriorTag) && It->GetActorLabel() == One.Name) Actor = *It;
                }
                FActorSpawnParameters Params;
                Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
                AStaticMeshActor* Mesh = Actor ? Cast<AStaticMeshActor>(Actor) : World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform(One.Location), Params);
                if (!Mesh) continue;
                Mesh->Modify();
                Mesh->GetStaticMeshComponent()->SetStaticMesh(One.Mesh);
                Mesh->SetActorScale3D(One.Scale);
                Mesh->SetActorLabel(One.Name);
                Mesh->SetFolderPath(FName(*Folder));
                Mesh->Tags.AddUnique(InteriorTag);
                Actor = Mesh;
            }
            if (!bDry)
            {
                Actor->Modify();
                Actor->SetActorLocationAndRotation(One.Location, FRotator(0.0, One.Yaw, 0.0), false, nullptr, ETeleportType::TeleportPhysics);
                Actor->Tags.AddUnique(InteriorTag);
                Actor->MarkPackageDirty();
                Placed.Add(Actor);
                if (One.Floor != INDEX_NONE && Spec.Items[One.Floor].bFront) Front.Add(Actor);
                // How it is used, declared on it so a later move's walk check judges it as laid (McpWalkFix.h).
                McpPlacement::DeclareAccess(*Actor, One.Floor == INDEX_NONE ? McpPlacement::EAccess::Shape
                                                    : Spec.Items[One.Floor].bFront ? McpPlacement::EAccess::Front : McpPlacement::EAccess::Side);
            }
            const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("name"), One.Name);
            Row->SetArrayField(TEXT("location"), McpHandlerUtils::RoundedVectorToJsonArray(One.Location));
            Row->SetNumberField(TEXT("yaw"), FMath::RoundToDouble(One.Yaw));
            if (!One.On.IsEmpty()) Row->SetStringField(TEXT("on"), One.On);
            Rows.Add(MakeShared<FJsonValueObject>(Row));
        }
        if (Transaction.IsSet() && Placed.Num() > 0) Transaction->DescribeInto(Result);
    }
    Result->SetStringField(TEXT("outcome"), TEXT("layout"));
    Result->SetArrayField(TEXT("placed"), Rows);
    Result->SetNumberField(TEXT("settleSteps"), Settled.Steps);
    TArray<FString> Names;
    for (const AActor* Actor : Placed) Names.Add(Actor->GetActorLabel());
    if (!bDry) Result->SetArrayField(TEXT("affectedActors"), McpHandlerUtils::ToJsonStringArray(Names));
    // The proof: audit_interior on what stands (a dry run has nothing standing to judge).
    const TSharedPtr<FJsonObject> Proof = bDry ? nullptr : Audit(World, Spec.Room, Placed, Obstacles, Texts, Front);
    if (Proof) Result->SetObjectField(TEXT("proof"), Proof);
    const FString Verdict = Proof ? Proof->GetStringField(TEXT("verdict")) : FString(TEXT("not_run"));
    Result->SetStringField(TEXT("verdict"), Verdict);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s %d piece(s) in the room; proof %s."), bDry ? TEXT("Planned") : TEXT("Laid"),
                                  Rows.Num(), *Verdict), Result);
    return true;
}
} // namespace McpInterior
