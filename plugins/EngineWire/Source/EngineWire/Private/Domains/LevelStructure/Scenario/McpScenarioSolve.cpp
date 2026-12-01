// Copyright (c) 2025 EngineWire Contributors
//
// generate_scenario's search (McpScenario.h): the placement as an answer set program solved by clingo, the conflict
// shrunk to the rules it needs, and the placement checked again on its real coordinates.

#include "Domains/LevelStructure/Scenario/McpScenario.h"

#include "HAL/PlatformTime.h"
#include "McpAsp.h"
#include "Misc/StringBuilder.h"

namespace McpScenario
{
namespace
{

// Instance I of object O is its K-th; it stands on one point of O's domain when present. Point (X, Y) of A and point
// (X + DX, Y + DY) of B are an offset apart, and each rule is written over offsets so that it grounds once per point
// and row, never once per pair of points:
// - min: per row offset DY, the columns near(N, DY, Lo, Hi) closer than the min. Each A marks those columns of that
//   row (near/4, its end carried along the row), and no B may stand on one; an object's own pairs leave its own point
//   out of the rows it marks, and nearsame(N) then forbids two on one point.
// - max: per row offset DY, the columns far(N, DY, Lo, Hi) within the max (farrow: none). No B stands left of Lo or
//   right of Hi of it, which left/right (some B at or before, at or after a column of a row) answer.
// - overlap: seen from above each instance covers the half-step cells foot(I, DX, DY) its box meets (of its point's
//   cell); no two instances share a cell. Two boxes that overlap share a cell, so a placement kept never overlaps.
// Every rule is guarded by rule(Name): solved with all of them assumed, and an unsatisfiable answer names the rules in
// conflict.
const TCHAR* const Encoding = TEXT(R"ASP(
{ present(I) } :- inst(I,O,K).
present(I) :- inst(I,O,K), inst(J,O,K+1), present(J).
present(I) :- rule(count(O)), inst(I,O,K), cmin(O,N), K < N.
1 { at(I,X,Y) : cand(O,X,Y) } 1 :- present(I), inst(I,O,_).
occ(O,X,Y) :- at(I,X,Y), inst(I,O,_).
:- rule(ground(O)), occ(O,X,Y), noground(O,X,Y).
cover(I,O,X2,Y2) :- at(I,X,Y), inst(I,O,_), foot(I,DX,DY), X2 = 2*X+DX, Y2 = 2*Y+DY.
covered(O,X,Y) :- cover(_,O,X,Y).
:- rule(overlap(A,B)), A < B, covered(A,X,Y), covered(B,X,Y).
:- rule(overlap(A,A)), covered(A,X,Y), #count{ I : cover(I,A,X,Y) } > 1.
near(N,Y+DY,X+Lo,X+Hi) :- req(N,A,_), occ(A,X,Y), nearrow(N,DY,Lo,Hi).
near(N,Y,C+1,E) :- near(N,Y,C,E), C < E.
:- rule(require(N)), req(N,_,B), near(N,Y,C,_), occ(B,C,Y).
:- rule(require(N)), req(N,A,A), nearsame(N), occ(A,X,Y), #count{ I : at(I,X,Y), inst(I,A,_) } > 1.
farof(B) :- req(N,_,B), far(N,_,_,_).
farof(B) :- req(N,_,B), farrow(N,_).
row(B,Y) :- occ(B,_,Y), farof(B).
left(B,X,Y) :- occ(B,X,Y), farof(B).
left(B,X+1,Y) :- left(B,X,Y), X < xhi.
right(B,X,Y) :- occ(B,X,Y), farof(B).
right(B,X-1,Y) :- right(B,X,Y), X > xlo.
:- rule(require(N)), req(N,A,B), far(N,DY,Lo,Hi), occ(A,X,Y), left(B,X+Lo-1,Y+DY).
:- rule(require(N)), req(N,A,B), far(N,DY,Lo,Hi), occ(A,X,Y), right(B,X+Hi+1,Y+DY).
:- rule(require(N)), req(N,A,B), farrow(N,DY), occ(A,X,Y), row(B,Y+DY).
{ rule(R) } :- name(R).
#defined cmin/2. #defined noground/3. #defined foot/3. #defined req/3. #defined nearrow/4. #defined nearsame/1.
#defined far/4. #defined farrow/2.
#show at/3.
)ASP");

struct FRule
{
    FString Atom;  // rule(...) as assumed
    FString Label; // as a conflict names it
    bool bCells = false; // an overlap rule, judged on cells: a conflict through it is not proved on the real sizes
};

int32 IndexOf(const FSpec& Spec, const FString& Id)
{
    return Spec.Objects.IndexOfByPredicate([&Id](const FObject& Object) { return Object.Id == Id; });
}

// The half-step cells a box from Low to High (about a point at the centre of cell 0) meets: cell K holds
// [(K - 1/2) h, (K + 1/2) h). Empty (Lo > Hi) when the box, shrunk by what may touch, is gone.
void Cells(double Low, double High, double Half, int32& Lo, int32& Hi)
{
    Lo = FMath::FloorToInt((Low + Touch) / Half + 0.5);
    Hi = Low + Touch <= High - Touch ? FMath::FloorToInt((High - Touch) / Half + 0.5) : Lo - 1;
}

TArray<FRule> RulesOf(const FSpec& Spec)
{
    TArray<FRule> Rules;
    for (int32 O = 0; O < Spec.Objects.Num(); ++O)
    {
        const FObject& Object = Spec.Objects[O];
        if (Object.CountMin() > 0) Rules.Add({FString::Printf(TEXT("rule(count(%d))"), O), CountLabel(Object)});
        if (Object.bOnGround && Object.CountMax() > 0) Rules.Add({FString::Printf(TEXT("rule(ground(%d))"), O), GroundLabel(Object)});
        for (int32 B = O; B < Spec.Objects.Num() && !Object.bMayOverlap; ++B)
        {
            const FObject& Other = Spec.Objects[B];
            if (!Other.bMayOverlap && (B == O ? Object.CountMax() > 1 : Object.CountMax() > 0 && Other.CountMax() > 0))
            {
                Rules.Add({FString::Printf(TEXT("rule(overlap(%d,%d))"), O, B), OverlapLabel(Object, Other), true});
            }
        }
    }
    for (int32 N = 0; N < Spec.Requires.Num(); ++N)
    {
        Rules.Add({FString::Printf(TEXT("rule(require(%d))"), N), Spec.Requires[N].Label()});
    }
    return Rules;
}

// The facts of Draw: instances, domains, the ground, and each rule's offsets.
FString Facts(const FProblem& Problem, const FDraw& Draw, const TArray<FRule>& Rules)
{
    const FSpec& Spec = Problem.Spec;
    TStringBuilder<1024> Out;
    for (const FRule& Rule : Rules) Out << TEXT("name(") << Rule.Atom.Mid(5, Rule.Atom.Len() - 6) << TEXT(").\n");
    for (int32 O = 0; O < Spec.Objects.Num(); ++O)
    {
        const FDomain& D = Problem.Domains[O];
        Out << TEXT("cand(") << O << TEXT(',') << D.X0 << TEXT("..") << D.X1 << TEXT(',') << D.Y0 << TEXT("..") << D.Y1 << TEXT(").\n");
        if (Spec.Objects[O].CountMin() > 0) Out << TEXT("cmin(") << O << TEXT(',') << Spec.Objects[O].CountMin() << TEXT(").\n");
        for (int32 X = D.X0; Spec.Objects[O].bOnGround && X <= D.X1; ++X)
        {
            for (int32 Y = D.Y0; Y <= D.Y1; ++Y)
            {
                if (!Draw.Ground[O].Contains(FIntPoint(X, Y))) Out << TEXT("noground(") << O << TEXT(',') << X << TEXT(',') << Y << TEXT(").\n");
            }
        }
    }
    const auto Offset = [&Problem](int32 A, int32 B, int32 DX, int32 DY)
    { return FVector2D(DX * Problem.Step, DY * Problem.Step) + Problem.Domains[B].Sub - Problem.Domains[A].Sub; };
    const double Half = Problem.Step * 0.5;
    for (int32 I = 0; I < Draw.Instances.Num(); ++I)
    {
        const FPlaced& A = Draw.Instances[I];
        Out << TEXT("inst(") << I << TEXT(',') << A.Object << TEXT(',') << A.Instance << TEXT(").\n");
        const FVector2D& Sub = Problem.Domains[A.Object].Sub;
        int32 X0 = 0, X1 = -1, Y0 = 0, Y1 = -1;
        if (!Spec.Objects[A.Object].bMayOverlap)
        {
            Cells(Sub.X + A.Plan.Min.X, Sub.X + A.Plan.Max.X, Half, X0, X1);
            Cells(Sub.Y + A.Plan.Min.Y, Sub.Y + A.Plan.Max.Y, Half, Y0, Y1);
        }
        for (int32 X = X0; X <= X1; ++X)
        {
            for (int32 Y = Y0; Y <= Y1; ++Y) Out << TEXT("foot(") << I << TEXT(',') << X << TEXT(',') << Y << TEXT(").\n");
        }
    }
    for (int32 N = 0; N < Spec.Requires.Num(); ++N)
    {
        const FRequire& Rule = Spec.Requires[N];
        const int32 A = IndexOf(Spec, Rule.A), B = IndexOf(Spec, Rule.B);
        const FDomain& DA = Problem.Domains[A];
        const FDomain& DB = Problem.Domains[B];
        Out << TEXT("req(") << N << TEXT(',') << A << TEXT(',') << B << TEXT(").\n");
        if (A == B && Rule.Min > 0.0) Out << TEXT("nearsame(") << N << TEXT(").\n");
        const bool bMax = Rule.Max < TNumericLimits<double>::Max();
        for (int32 DY = DB.Y0 - DA.Y1; DY <= DB.Y1 - DA.Y0; ++DY)
        {
            // Distance grows away from the nearest column, so the columns closer than the min and those within the max
            // are each one run; an object's own row leaves out its own point, splitting the near run in two.
            int32 NearLo = MAX_int32, NearHi = MIN_int32, FarLo = MAX_int32, FarHi = MIN_int32;
            for (int32 DX = DB.X0 - DA.X1; DX <= DB.X1 - DA.X0; ++DX)
            {
                const double Apart = Offset(A, B, DX, DY).Size();
                if (Apart < Rule.Min) { NearLo = FMath::Min(NearLo, DX); NearHi = FMath::Max(NearHi, DX); }
                if (Apart <= Rule.Max) { FarLo = FMath::Min(FarLo, DX); FarHi = FMath::Max(FarHi, DX); }
            }
            const auto Near = [&Out, N, DY](int32 Lo, int32 Hi)
            {
                if (Lo <= Hi) Out << TEXT("nearrow(") << N << TEXT(',') << DY << TEXT(',') << Lo << TEXT(',') << Hi << TEXT(").\n");
            };
            if (A == B && DY == 0) { Near(NearLo, -1); Near(1, NearHi); }
            else Near(NearLo, NearHi);
            if (bMax && FarLo > FarHi) Out << TEXT("farrow(") << N << TEXT(',') << DY << TEXT(").\n");
            else if (bMax) Out << TEXT("far(") << N << TEXT(',') << DY << TEXT(',') << FarLo << TEXT(',') << FarHi << TEXT(").\n");
        }
    }
    return FString(Out.ToString());
}

// The placement an answer set gives, in instance order, each on its real coordinates.
TArray<FPlaced> Read(const FProblem& Problem, const FDraw& Draw, const TArray<McpAsp::FAtom>& Model)
{
    TArray<TPair<int32, FPlaced>> Ordered;
    for (const McpAsp::FAtom& Atom : Model)
    {
        const int32 I = Atom.Name == TEXT("at") && Atom.Args.Num() == 3 ? FCString::Atoi(*Atom.Args[0]) : INDEX_NONE;
        if (!Draw.Instances.IsValidIndex(I)) continue;
        FPlaced Place = Draw.Instances[I];
        const FObject& Object = Problem.Spec.Objects[Place.Object];
        Place.Point = FIntPoint(FCString::Atoi(*Atom.Args[1]), FCString::Atoi(*Atom.Args[2]));
        const FVector2D Where = Problem.At(Place.Object, Place.Point.X, Place.Point.Y, Draw.Offset);
        Place.Location.X = Where.X;
        Place.Location.Y = Where.Y;
        const double* Top = Object.bOnGround ? Draw.Ground[Place.Object].Find(Place.Point) : nullptr;
        const FBox Local = Object.LocalBoxes.IsValidIndex(Place.Choice) ? Object.LocalBoxes[Place.Choice] : FBox(FVector(-Object.Radius), FVector(Object.Radius));
        Place.Location.Z = Top ? *Top - Local.Min.Z * Place.Scale : Place.Location.Z;
        Ordered.Emplace(I, Place);
    }
    Ordered.Sort([](const TPair<int32, FPlaced>& A, const TPair<int32, FPlaced>& B) { return A.Key < B.Key; });
    TArray<FPlaced> Out;
    for (const TPair<int32, FPlaced>& Entry : Ordered) Out.Add(Entry.Value);
    return Out;
}
} // namespace

FSolved Solve(const FProblem& Problem, const FDraw& Draw, double BudgetSeconds)
{
    FSolved Out;
    const double Began = FPlatformTime::Seconds();
    const double Deadline = Began + BudgetSeconds;
    const TArray<FRule> Rules = RulesOf(Problem.Spec);
    int32 Low = 0, High = 0;
    for (const FDomain& D : Problem.Domains) { Low = FMath::Min(Low, D.X0); High = FMath::Max(High, D.X1); }
    McpAsp::FRequest Request;
    Request.Program = Facts(Problem, Draw, Rules) + Encoding;
    Request.Constants = {{TEXT("xlo"), FString::FromInt(2 * Low - High - 1)}, {TEXT("xhi"), FString::FromInt(2 * High - Low + 1)}};
    // Randomized so each seed gives its own placement (generate_dungeon's settings).
    Request.Options = {FString::Printf(TEXT("--seed=%d"), Draw.Seed), TEXT("--rand-freq=0.2"), TEXT("--sign-def=rnd")};
    const auto Run = [&Request, &Rules](const TArray<int32>& Active, double Budget)
    {
        Request.BudgetSeconds = Budget;
        Request.Assume.Reset();
        Request.AssumeNot.Reset();
        for (int32 Index = 0; Index < Rules.Num(); ++Index) (Active.Contains(Index) ? Request.Assume : Request.AssumeNot).Add(Rules[Index].Atom);
        return McpAsp::Solve(Request);
    };
    TArray<int32> All;
    for (int32 Index = 0; Index < Rules.Num(); ++Index) All.Add(Index);
    const McpAsp::FResult First = Run(All, BudgetSeconds);
    if (First.Outcome == McpAsp::EOutcome::Sat)
    {
        Out.Placed = Read(Problem, Draw, First.Models[0]);
        const TArray<FString> Broken = Check(Problem, Draw, Out.Placed);
        Out.Outcome = Broken.Num() > 0 ? EOutcome::Error : EOutcome::Found;
        Out.Why = Broken.Num() > 0 ? TEXT("The placement failed the check on its real coordinates (") + FString::Join(Broken, TEXT(", ")) + TEXT(")") : FString();
    }
    else if (First.Outcome != McpAsp::EOutcome::Unsat)
    {
        Out.Outcome = First.Outcome == McpAsp::EOutcome::Timeout ? EOutcome::Timeout : EOutcome::Error;
        Out.Why = First.Error;
    }
    else
    {
        // Shrink the conflict: a rule whose removal leaves it unsatisfiable is not needed for it. A try that runs out
        // of time keeps its rule, and the conflict is then not proved smallest.
        TArray<int32> Conflict;
        for (const FString& Atom : First.Core)
        {
            const int32 Index = Rules.IndexOfByPredicate([&Atom](const FRule& Rule) { return Rule.Atom == Atom; });
            if (Index != INDEX_NONE) Conflict.Add(Index);
        }
        Conflict = Conflict.Num() > 0 ? Conflict : All;
        Out.bMinimal = true;
        for (int32 Index = 0; Index < Conflict.Num();)
        {
            TArray<int32> Without = Conflict;
            Without.RemoveAt(Index);
            const double Left = Deadline - FPlatformTime::Seconds();
            const McpAsp::FResult Try = Left > 0.05 ? Run(Without, Left) : McpAsp::FResult();
            if (Try.Outcome == McpAsp::EOutcome::Unsat)
            {
                Conflict = Without;
                continue;
            }
            Out.bMinimal &= Try.Outcome == McpAsp::EOutcome::Sat;
            ++Index;
        }
        bool bCells = false;
        for (const int32 Index : Conflict)
        {
            Out.Conflict.Add(Rules[Index].Label);
            bCells |= Rules[Index].bCells;
        }
        Out.Outcome = bCells ? EOutcome::Unsatisfied : EOutcome::Impossible;
    }
    Out.Seconds = FPlatformTime::Seconds() - Began;
    return Out;
}
} // namespace McpScenario
