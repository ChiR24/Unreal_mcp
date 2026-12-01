// Copyright (c) 2025 EngineWire Contributors
//
// The decompiled program's parts read as PCG rules (McpPlacementDecompile.h). The closed form of a part's positions
// names its rule and its parameters; every rule is then checked against the instances the part places, and a part that
// one does not reproduce within the tolerances stays as points.

#include "Decompile/McpPlacementDecompile.h"

namespace McpPlacement
{
namespace
{
const FName OpMapT(TEXT("MapT")), OpMapTR(TEXT("MapTR")), OpMapTRS(TEXT("MapTRS")), OpUnion(TEXT("Union"));
const FName OpTab(TEXT("Tab")), OpTab2(TEXT("Tab2")), OpPolar(TEXT("Polar"));

bool Vec(const FMcpTerm& Term, FVector& Out)
{
    if (Term.Children.Num() != 3 || !Term.Children[0].IsNum() || !Term.Children[1].IsNum() || !Term.Children[2].IsNum())
    {
        return false;
    }
    Out = FVector(Term.Children[0].Value, Term.Children[1].Value, Term.Children[2].Value);
    return true;
}

bool Count(const FMcpTerm& Term, int32& Out)
{
    Out = Term.IsNum() ? FMath::RoundToInt(Term.Value) : -1;
    return Out > 0;
}

// The first map in a part, depth first: its first child is the list of positions.
const FMcpTerm* FindMap(const FMcpTerm& Term)
{
    if ((Term.Op == OpMapT || Term.Op == OpMapTR || Term.Op == OpMapTRS) && Term.Children.Num() > 0)
    {
        return &Term;
    }
    for (const FMcpTerm& Child : Term.Children)
    {
        if (const FMcpTerm* Found = FindMap(Child))
        {
            return Found;
        }
    }
    return nullptr;
}

void Flatten(const FMcpTerm& Term, TArray<const FMcpTerm*>& Out)
{
    if (Term.Op != OpUnion)
    {
        Out.Add(&Term);
        return;
    }
    for (const FMcpTerm& Child : Term.Children)
    {
        Flatten(Child, Out);
    }
}

FQuat QuatOf(const FMcpCadInstance& Instance)
{
    return FRotator(Instance.Rotation.X, Instance.Rotation.Y, Instance.Rotation.Z).Quaternion();
}

double Degrees(const FQuat& A, const FQuat& B)
{
    return FMath::RadiansToDegrees(A.AngularDistance(B));
}

// The spline's own frame at rule point Index: a row along its step, a ring along its tangent (Z up).
FQuat Frame(const FPart& Part, int32 Index)
{
    if (Part.Rule == ERule::Ring)
    {
        return FRotator(0.0, RingTangentYaw(Part.Start + Index * Part.Step, Part.Step), 0.0).Quaternion();
    }
    return FRotationMatrix::MakeFromXZ(Part.B, FVector::UpVector).ToQuat();
}

// The rule's parameters from the closed form of the positions, or false (and why) when no rule has that form.
bool ReadRule(const FMcpTerm& List, int32 Placed, const FMcpCadOptions& Options, FPart& Out)
{
    const TArray<FMcpTerm>& K = List.Children;
    if (List.Op == OpTab && K.Num() == 3 && Count(K[0], Out.N) && Vec(K[1], Out.A) && Vec(K[2], Out.B) && Out.N >= 2)
    {
        Out.Rule = ERule::Row;
        return true;
    }
    if (List.Op == OpTab2 && K.Num() == 5 && Count(K[0], Out.N) && Count(K[1], Out.M) && Vec(K[2], Out.A) && Vec(K[3], Out.B) && Vec(K[4], Out.C) && Out.N >= 2 && Out.M >= 2)
    {
        Out.Rule = ERule::Grid;
        return true;
    }
    if (List.Op == OpPolar && K.Num() == 5 && Count(K[0], Out.N) && Vec(K[1], Out.Centre) && K[2].IsNum() && K[3].IsNum() && K[4].IsNum())
    {
        Out.Radius = K[2].Value;
        Out.Start = K[3].Value;
        Out.Step = K[4].Value;
        // A closed spline samples a whole turn; an arc short of one has no rule here.
        if (FMath::Abs(FMath::Abs(Out.N * Out.Step) - 360.0) > Options.AngleTolerance * Out.N)
        {
            Out.Why = FString::Printf(TEXT("an arc of %d over %.1f degrees, not a whole ring"), Out.N, FMath::Abs((Out.N - 1) * Out.Step));
            return false;
        }
        Out.Rule = ERule::Ring;
        return true;
    }
    Out.Why = FString::Printf(TEXT("%d positions with no closed form"), Placed);
    return false;
}

// Rule point for each instance, nearest first; false (and why) unless each instance has its own within the tolerance.
bool Match(const FPart& Part, const TArray<FTransform>& Rule, const FMcpCadOptions& Options, TArray<int32>& OutOf, FString& OutWhy)
{
    if (Rule.Num() != Part.Instances.Num())
    {
        OutWhy = FString::Printf(TEXT("the rule places %d, the part %d"), Rule.Num(), Part.Instances.Num());
        return false;
    }
    TArray<bool> Used;
    Used.Init(false, Rule.Num());
    OutOf.Init(INDEX_NONE, Part.Instances.Num());
    for (int32 I = 0; I < Part.Instances.Num(); ++I)
    {
        double Best = TNumericLimits<double>::Max();
        for (int32 R = 0; R < Rule.Num(); ++R)
        {
            const double D = FVector::Dist(Rule[R].GetLocation(), Part.Instances[I].Position);
            if (!Used[R] && D < Best)
            {
                Best = D;
                OutOf[I] = R;
            }
        }
        if (OutOf[I] == INDEX_NONE || Best > Options.PositionTolerance)
        {
            OutWhy = FString::Printf(TEXT("an instance lies %.2f cm from its rule point"), Best);
            return false;
        }
        Used[OutOf[I]] = true;
    }
    return true;
}

// Turn and scale shared by the part, absolute or after the spline's frame; false (and why) when they vary otherwise.
bool ReadTurn(FPart& Part, const TArray<int32>& Of, const FMcpCadOptions& Options, FString& OutWhy)
{
    const FMcpCadInstance& First = Part.Instances[0];
    Part.Scale = First.Scale;
    Part.Turn = QuatOf(First);
    bool bSame = true;
    for (const FMcpCadInstance& Each : Part.Instances)
    {
        if (!(Each.Scale - Part.Scale).IsNearlyZero(Options.ScaleTolerance))
        {
            OutWhy = TEXT("the scales vary");
            return false;
        }
        bSame &= Degrees(QuatOf(Each), Part.Turn) <= Options.AngleTolerance;
    }
    Part.bAbsolute = bSame;
    if (bSame)
    {
        return true;
    }
    if (Part.Rule == ERule::Grid)
    {
        OutWhy = TEXT("a grid whose turns vary");
        return false;
    }
    Part.Turn = Frame(Part, Of[0]).Inverse() * QuatOf(First);
    for (int32 I = 0; I < Part.Instances.Num(); ++I)
    {
        if (Degrees(Frame(Part, Of[I]) * Part.Turn, QuatOf(Part.Instances[I])) > Options.AngleTolerance)
        {
            OutWhy = TEXT("the turns follow neither one rotation nor the spline");
            return false;
        }
    }
    return true;
}
} // namespace

const TCHAR* RuleName(ERule Rule)
{
    switch (Rule)
    {
    case ERule::Row: return TEXT("row");
    case ERule::Grid: return TEXT("grid");
    case ERule::Ring: return TEXT("ring");
    default: return TEXT("points");
    }
}

double RingTangentYaw(double Theta, double Step)
{
    return FRotator::NormalizeAxis(Theta + (Step >= 0.0 ? 90.0 : -90.0));
}

TArray<FTransform> RuleTransforms(const FPart& Part)
{
    TArray<FVector> At;
    if (Part.Rule == ERule::Row)
    {
        for (int32 I = 0; I < Part.N; ++I) At.Add(Part.A + I * Part.B);
    }
    else if (Part.Rule == ERule::Grid)
    {
        for (int32 I = 0; I < Part.N; ++I)
        {
            for (int32 J = 0; J < Part.M; ++J) At.Add(Part.A + I * Part.B + J * Part.C);
        }
    }
    else if (Part.Rule == ERule::Ring)
    {
        for (int32 I = 0; I < Part.N; ++I)
        {
            const double Theta = FMath::DegreesToRadians(Part.Start + I * Part.Step);
            At.Add(Part.Centre + Part.Radius * FVector(FMath::Cos(Theta), FMath::Sin(Theta), 0.0));
        }
    }
    TArray<FTransform> Out;
    for (int32 I = 0; I < At.Num(); ++I)
    {
        Out.Add(FTransform(Part.bAbsolute ? Part.Turn : Frame(Part, I) * Part.Turn, At[I], Part.Scale));
    }
    return Out;
}

TArray<FPart> Parts(const FMcpTerm& Program, const FMcpCadOptions& Options)
{
    TArray<const FMcpTerm*> Children;
    Flatten(Program, Children);
    TArray<FPart> Out;
    for (const FMcpTerm* Child : Children)
    {
        TArray<FMcpCadInstance> Placed;
        FString Error;
        if (!McpCadEvaluate(*Child, Placed, Error) || Placed.Num() == 0)
        {
            continue;
        }
        // A part of one mesh can be a rule; one of several stays as points, a part per mesh.
        TMap<FName, TArray<FMcpCadInstance>> ByMesh;
        for (const FMcpCadInstance& Each : Placed) ByMesh.FindOrAdd(Each.Mesh).Add(Each);
        const FMcpTerm* Map = ByMesh.Num() == 1 ? FindMap(*Child) : nullptr;
        for (TPair<FName, TArray<FMcpCadInstance>>& Group : ByMesh)
        {
            FPart Part;
            Part.Mesh = Group.Key;
            Part.Instances = MoveTemp(Group.Value);
            Part.Why = ByMesh.Num() > 1 ? TEXT("a part of several meshes") : TEXT("a lone instance");
            TArray<int32> Of;
            if (Map && Part.Instances.Num() > 1 && ReadRule(Map->Children[0], Part.Instances.Num(), Options, Part))
            {
                FString Why;
                const bool bAbsolute = Part.bAbsolute;
                const bool bFits = Match(Part, RuleTransforms(Part), Options, Of, Why) && ReadTurn(Part, Of, Options, Why);
                Part.Why = bFits ? FString() : Why;
                Part.Rule = bFits ? Part.Rule : ERule::Points;
                Part.bAbsolute = bFits ? Part.bAbsolute : bAbsolute;
            }
            Out.Add(MoveTemp(Part));
        }
    }
    return Out;
}
} // namespace McpPlacement
