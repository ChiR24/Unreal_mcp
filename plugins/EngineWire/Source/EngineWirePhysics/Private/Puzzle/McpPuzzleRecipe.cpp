// Copyright (c) 2025 EngineWire Contributors
//
// The puzzle director as a behaviour recipe (McpBlueprintBehaviour::Author), plain engine nodes only
// (McpPuzzleDirector.h). Tick: each plate's pressed flag from the crates' places; each gate sunk or raised; each
// bridge's plank set simulating once its plate is down; and, with probes in the world, the plan's replay. Each probe's
// movement ticks after the director (a tick prerequisite), so a launch and the input held with it reach the probe's
// very next movement step, as a player's jump and held input do. BeginPlay turns the tick off when the level holds
// another build than the class (McpPhysicsDirector::AddBuildCheck): the graph bakes the layout.

#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "McpPhysicsDirector.h"
#include "Puzzle/McpPuzzleDirector.h"

namespace McpPuzzle
{
namespace
{
using namespace McpRecipeSteps;
const FString PuzzleCategory = TEXT("Puzzle");
const TCHAR* const ActorClass = TEXT("/Script/Engine.Actor");
const TCHAR* const MoveClass = TEXT("/Script/Engine.CharacterMovementComponent");

FString PuzzleNum(int32 V) { return FString::FromInt(V); }
FString PuzzleAnd(FWriter& W, const FString& A, const FString& B) { return W.Pure(TEXT("BooleanAND"), MathLib, {{TEXT("A"), A}, {TEXT("B"), B}}); }
FString PuzzleIs(FWriter& W, const FString& Pin, int32 V) { return W.Op(TEXT("EqualEqual_IntInt"), Pin, PuzzleNum(V)); }
FString PuzzleVector(FWriter& W, const FVector& V) { return W.Pure(TEXT("MakeVector"), MathLib, {{TEXT("X"), Num(V.X)}, {TEXT("Y"), Num(V.Y)}, {TEXT("Z"), Num(V.Z)}}); }
FString PuzzleWhere(FWriter& W, const FString& Actor) { return W.Pure(TEXT("K2_GetActorLocation"), ActorClass, {{TEXT("self"), Actor}}); }
void PuzzleStore(FWriter& W, const TCHAR* Array, const FString& Index, const FString& Item)
{
    W.Call(TEXT("Array_Set"), ArrayLib, {{TEXT("TargetArray"), W.Get(Array)}, {TEXT("Index"), Index}, {TEXT("Item"), Item}, {TEXT("bSizeToFit"), TEXT("true")}});
}
void PuzzlePlace(FWriter& W, const FString& Actor, const FString& Where)
{
    W.Call(TEXT("K2_SetActorLocation"), ActorClass, {{TEXT("self"), Actor}, {TEXT("NewLocation"), Where}, {TEXT("bSweep"), TEXT("false")}, {TEXT("bTeleport"), TEXT("true")}});
}
/** Body runs when Condition holds; the flow goes on after it either way. */
void PuzzleMaybe(FWriter& W, const FString& Condition, TFunctionRef<void()> Body)
{
    const FString Else = W.If(Condition);
    Body();
    W.Open.Add(Else);
}
/** A pin's object as a Character (a pure cast), and that character's movement component. */
FString PuzzleMovement(FWriter& W, const FString& Actor, FString& Character)
{
    const FString Cast = W.Id();
    const TSharedPtr<FJsonObject> Step = W.S.Node(Cast, TEXT("Cast"));
    Step->SetStringField(TEXT("targetClass"), TEXT("Character")), Step->SetBoolField(TEXT("pure"), true);
    W.S.Link(Actor, FWriter::PinOf(Cast, TEXT("Object")));
    Character = FWriter::PinOf(Cast, TEXT("AsCharacter"));
    const FString Get = W.Id();
    W.S.Node(Get, TEXT("VariableGet"), TEXT("CharacterMovement"), TEXT("/Script/Engine.Character"));
    W.S.Link(Character, FWriter::PinOf(Get, TEXT("self")));
    return FWriter::PinOf(Get, TEXT("CharacterMovement"));
}
/** The crate nearest Point into PuzzleBest. */
void PuzzleNearest(FWriter& W, const FString& Crates, const FVector& Point)
{
    W.Set(Vars::BestDist, TEXT("1e12"));
    W.ForEach(Crates, [&W, &Point](const FString& Crate) {
        const FString D = W.Pure(TEXT("Vector_Distance"), MathLib, {{TEXT("V1"), PuzzleWhere(W, Crate)}, {TEXT("V2"), PuzzleVector(W, Point)}});
        W.If(W.Op(TEXT("Less_DoubleDouble"), D, W.Get(Vars::BestDist)));
        W.Set(Vars::BestDist, D);
        W.Set(Vars::Best, Crate);
    });
}

FSteps TickSteps(const FDirectorData& D)
{
    FWriter W(TEXT("pt"), TEXT("$puzzle_tick.then"));
    const FString Crates = W.CallFor(TEXT("GetAllActorsWithTag"), StaticsLib, {{TEXT("WorldContextObject"), W.Self()}, {TEXT("Tag"), CrateTag}}, TEXT("OutActors"));
    for (int32 Q = 0; Q < D.PlateTop.Num(); ++Q)
    {
        PuzzleStore(W, Vars::Pressed, PuzzleNum(Q), TEXT("0"));
        W.ForEach(Crates, [&W, &D, Q](const FString& Crate) {
            const FString At = W.Id();
            W.S.Call(At, TEXT("BreakVector"), MathLib);
            W.S.Link(PuzzleWhere(W, Crate), FWriter::PinOf(At, TEXT("InVec")));
            auto Near = [&W](const FString& V, const FString& C, const FString& Half) {
                return W.Op(TEXT("LessEqual_DoubleDouble"), W.Pure(TEXT("Abs"), MathLib, {{TEXT("A"), W.Op(TEXT("Subtract_DoubleDouble"), V, C)}}), Half);
            };
            const FString Plate = W.Get(Vars::PlateHalf);
            const FString Over = PuzzleAnd(W, Near(FWriter::PinOf(At, TEXT("X")), W.At(Vars::PlateX, PuzzleNum(Q)), Plate), Near(FWriter::PinOf(At, TEXT("Y")), W.At(Vars::PlateY, PuzzleNum(Q)), Plate));
            const FString Low = W.Op(TEXT("LessEqual_DoubleDouble"), W.Op(TEXT("Subtract_DoubleDouble"), FWriter::PinOf(At, TEXT("Z")), W.At(Vars::PlateZ, PuzzleNum(Q))),
                                     W.Op(TEXT("Add_DoubleDouble"), W.Get(Vars::CrateHalf), TEXT("15.0")));
            W.If(PuzzleAnd(W, Over, Low));
            PuzzleStore(W, Vars::Pressed, PuzzleNum(Q), TEXT("1"));
        });
    }
    for (int32 G = 0; G < D.GateClosed.Num(); ++G)
    {
        FString Open = TEXT("true");
        for (const int32 Q : D.GatePlates[G])
        {
            const FString Down = PuzzleIs(W, W.At(Vars::Pressed, PuzzleNum(Q)), 1);
            Open = Open == TEXT("true") ? Down : PuzzleAnd(W, Open, Down);
        }
        const FString Sink = W.Pure(TEXT("SelectFloat"), MathLib, {{TEXT("A"), Num(D.GateDrop[G])}, {TEXT("B"), TEXT("0.0")}, {TEXT("bPickA"), Open}});
        const FString Z = W.Op(TEXT("Subtract_DoubleDouble"), Num(D.GateClosed[G].Z), Sink);
        PuzzlePlace(W, W.At(Vars::Gates, PuzzleNum(G)),
                    W.Pure(TEXT("MakeVector"), MathLib, {{TEXT("X"), Num(D.GateClosed[G].X)}, {TEXT("Y"), Num(D.GateClosed[G].Y)}, {TEXT("Z"), Z}}));
    }
    for (int32 R = 0; R < D.BridgePlate.Num(); ++R)
    {
        PuzzleMaybe(W, PuzzleIs(W, W.At(Vars::Pressed, PuzzleNum(D.BridgePlate[R])), 1), [&W, R]() {
            W.Call(TEXT("SetSimulatePhysics"), TEXT("/Script/Engine.PrimitiveComponent"), {{TEXT("self"), W.At(Vars::Planks, PuzzleNum(R))}, {TEXT("bSimulate"), TEXT("true")}});
        });
    }
    if (D.Steps.Num() == 0 || D.ProbeClass.IsEmpty())
    {
        return W.S;
    }
    // the replay, while probes are in the world
    const FString Probes = W.CallFor(TEXT("GetAllActorsOfClass"), StaticsLib, {{TEXT("WorldContextObject"), W.Self()}, {TEXT("ActorClass"), D.ProbeClass}}, TEXT("OutActors"));
    const FString Count = W.Pure(TEXT("Array_Length"), ArrayLib, {{TEXT("TargetArray"), Probes}});
    W.If(W.Op(TEXT("GreaterEqual_IntInt"), Count, PuzzleNum(D.Probes)));
    W.Set(TEXT("PuzzleProbes"), Probes);
    const FString Clock = W.Pure(TEXT("GetGameTimeInSeconds"), StaticsLib, {{TEXT("WorldContextObject"), W.Self()}});
    PuzzleMaybe(W, W.Op(TEXT("Less_DoubleDouble"), W.Get(Vars::Start), TEXT("0.0")), [&W, &Probes, &Clock]() {
        W.Set(Vars::Start, Clock);
        W.ForEach(Probes, [&W](const FString& Probe) {
            FString Character;
            const FString Move = PuzzleMovement(W, Probe, Character);
            W.Call(TEXT("DisableMovement"), MoveClass, {{TEXT("self"), Move}});
            W.Call(TEXT("AddTickPrerequisiteActor"), TEXT("/Script/Engine.ActorComponent"), {{TEXT("self"), Move}, {TEXT("PrerequisiteActor"), W.Self()}});
        });
    });
    const FString T = W.Op(TEXT("Subtract_DoubleDouble"), Clock, W.Get(Vars::Start));
    for (int32 K = 0; K < D.Steps.Num(); ++K)
    {
        const FReplayStep& S = D.Steps[K];
        if (!S.bJump && !S.bMovesCrate)
        {
            continue;
        }
        const FString Due = PuzzleAnd(W, W.Op(TEXT("GreaterEqual_DoubleDouble"), T, Num(S.At)), PuzzleIs(W, W.At(Vars::Done, PuzzleNum(K)), 0));
        PuzzleMaybe(W, Due, [&W, &S, &Crates, &Probes, K]() {
            PuzzleStore(W, Vars::Done, PuzzleNum(K), TEXT("1"));
            if (S.bMovesCrate)
            {
                PuzzleNearest(W, Crates, S.CrateFrom);
                PuzzlePlace(W, W.Get(Vars::Best), PuzzleVector(W, S.CrateTo));
            }
            if (S.bJump)
            {
                const FString Probe = W.At(TEXT("PuzzleProbes"), PuzzleNum(S.Probe));
                FString Character;
                const FString Move = PuzzleMovement(W, Probe, Character);
                PuzzlePlace(W, Probe, PuzzleVector(W, S.Takeoff));
                W.Call(TEXT("SetMovementMode"), MoveClass, {{TEXT("self"), Move}, {TEXT("NewMovementMode"), TEXT("MOVE_Falling")}, {TEXT("NewCustomMode"), TEXT("0")}});
                W.Call(TEXT("LaunchCharacter"), TEXT("/Script/Engine.Character"),
                       {{TEXT("self"), Character}, {TEXT("LaunchVelocity"), PuzzleVector(W, S.Launch)}, {TEXT("bXYOverride"), TEXT("true")}, {TEXT("bZOverride"), TEXT("true")}});
            }
        });
    }
    // where each launched probe is, until the tick it lands (step K then 2): the landing point the jump proof bounds,
    // not where it slides to after; once down it is parked again, out of the way of the jumps after it. Until then a
    // jump proven with the input held forward holds it.
    for (int32 K = 0; K < D.Steps.Num(); ++K)
    {
        const FReplayStep& S = D.Steps[K];
        if (!S.bJump)
        {
            continue;
        }
        PuzzleMaybe(W, PuzzleIs(W, W.At(Vars::Done, PuzzleNum(K)), 1), [&W, &S, K]() {
            const FString Probe = W.At(TEXT("PuzzleProbes"), PuzzleNum(S.Probe));
            const FString At = W.Id();
            W.S.Call(At, TEXT("BreakVector"), MathLib);
            W.S.Link(PuzzleWhere(W, Probe), FWriter::PinOf(At, TEXT("InVec")));
            for (const TCHAR* Axis : {TEXT("X"), TEXT("Y"), TEXT("Z")})
            {
                W.Set(FString::Printf(TEXT("%s%d%s"), Vars::ProbePrefix, S.Probe, Axis), FWriter::PinOf(At, Axis));
            }
            FString Character;
            const FString Move = PuzzleMovement(W, Probe, Character);
            PuzzleMaybe(W, W.Pure(TEXT("IsMovingOnGround"), MoveClass, {{TEXT("self"), Move}}), [&W, &S, &Probe, &Move, K]() {
                PuzzleStore(W, Vars::Done, PuzzleNum(K), TEXT("2"));
                PuzzlePlace(W, Probe, PuzzleVector(W, S.Park));
                W.Call(TEXT("DisableMovement"), MoveClass, {{TEXT("self"), Move}});
            });
            if (S.bHold)
            {
                PuzzleMaybe(W, PuzzleIs(W, W.At(Vars::Done, PuzzleNum(K)), 1), [&W, &S, &Character]() {
                    W.Call(TEXT("AddMovementInput"), TEXT("/Script/Engine.Pawn"),
                           {{TEXT("self"), Character}, {TEXT("WorldDirection"), PuzzleVector(W, S.Facing)}, {TEXT("ScaleValue"), TEXT("1.0")}, {TEXT("bForce"), TEXT("true")}});
                });
            }
        });
    }
    return W.S;
}

TSharedPtr<FJsonValue> PuzzleHook(const TCHAR* Id, const TCHAR* Event)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("id"), Id);
    Out->SetStringField(TEXT("event"), Event);
    return MakeShared<FJsonValueObject>(Out);
}
TSharedPtr<FJsonValue> PuzzleScalar(const FString& Name, const TCHAR* Type, const FString& Default) { return Variable(Name, Type, Default, true, PuzzleCategory); }
} // namespace

TSharedPtr<FJsonObject> DirectorRecipe(const FDirectorData& D)
{
    TArray<double> X, Y, Z;
    for (const FVector& P : D.PlateTop)
    {
        X.Add(P.X), Y.Add(P.Y), Z.Add(P.Z);
    }
    TArray<int32> Zeros, Done;
    Zeros.Init(0, D.PlateTop.Num()), Done.Init(0, D.Steps.Num());
    TArray<TSharedPtr<FJsonValue>> Variables = {
        Reals(Vars::PlateX, X, PuzzleCategory), Reals(Vars::PlateY, Y, PuzzleCategory), Reals(Vars::PlateZ, Z, PuzzleCategory),
        PuzzleScalar(Vars::PlateHalf, TEXT("Double"), Num(D.PlateHalf)), PuzzleScalar(Vars::CrateHalf, TEXT("Double"), Num(D.CrateHalf)),
        Ints(Vars::Pressed, Zeros, PuzzleCategory), Variable(Vars::Gates, TEXT("Array:Object:/Script/Engine.Actor"), FString(), true, PuzzleCategory),
        Variable(Vars::Planks, TEXT("Array:Object:/Script/Engine.PrimitiveComponent"), FString(), true, PuzzleCategory),
        PuzzleScalar(Vars::Start, TEXT("Double"), TEXT("-1.0")), Ints(Vars::Done, Done, PuzzleCategory),
        Variable(Vars::Best, TEXT("Object:/Script/Engine.Actor"), FString(), false, PuzzleCategory), PuzzleScalar(Vars::BestDist, TEXT("Double"), TEXT("0.0")),
        Variable(TEXT("PuzzleProbes"), TEXT("Array:Object:/Script/Engine.Actor"), FString(), false, PuzzleCategory)};
    for (int32 P = 0; P < D.Probes; ++P)
    {
        for (const TCHAR* Axis : {TEXT("X"), TEXT("Y"), TEXT("Z")})
        {
            Variables.Add(PuzzleScalar(FString::Printf(TEXT("%s%d%s"), Vars::ProbePrefix, P, Axis), TEXT("Double"), TEXT("-1000000000.0")));
        }
    }
    McpPhysicsDirector::AddBuildVariables(Variables, Vars::Build, PuzzleCategory);
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("description"), TEXT("Puzzle director: pressure plates read from the crates on them open their gates and drop their bridges."));
    Out->SetStringField(TEXT("tag"), Tag);
    Out->SetArrayField(TEXT("variables"), Variables);
    Out->SetArrayField(TEXT("hooks"), {PuzzleHook(TEXT("puzzle_tick"), TEXT("ReceiveTick")), PuzzleHook(TEXT("puzzle_begin"), TEXT("ReceiveBeginPlay"))});
    FWriter Check(TEXT("pb"), TEXT("$puzzle_begin.then"));
    McpPhysicsDirector::AddBuildCheck(Check, Vars::Build,
                                      TEXT("Puzzle director: this level does not hold the plates, gates and bridges its Blueprint was compiled for (that compile's "
                                           "level step was undone, or the level was not saved after it), so it moves nothing. Run compile_physics_puzzle again."));
    TArray<TSharedPtr<FJsonValue>> Graph = TickSteps(D).Out;
    Graph.Append(Check.S.Out);
    Out->SetArrayField(TEXT("eventGraph"), Graph);
    return Out;
}
} // namespace McpPuzzle
