// Copyright (c) 2025 EngineWire Contributors
//
// generate_scenario's ground (McpScenario.h): the lattice objects stand on, each object's domain on it, the attributes
// drawn from the seed, the ground under each point, and the independent check of a placement on its real coordinates.

#include "Domains/LevelStructure/Scenario/McpScenario.h"

#include "HAL/PlatformTime.h"

namespace McpScenario
{
namespace
{
constexpr double Snap = 1.0e-9;        // a coordinate this close to a lattice point is on it
constexpr int32 MaxSide = 256;         // lattice points along one side of an object's range
constexpr int32 DefaultSide = 20;      // lattice steps along the region's longer side by default
constexpr int64 MaxGround = 20000000;  // rules the program may ground: clingo grounds without a deadline
constexpr double Tolerance = 1.0e-6;   // the check's allowance for rounding of the coordinates

// One axis of a domain: the lattice indices inside Range, or the one index below a fixed value (or a range narrower
// than a step) with the remainder in Sub.
bool Axis(const FRange& Range, double Origin, double Step, int32& Lo, int32& Hi, double& Sub)
{
    Sub = 0.0;
    if (!Range.Fixed())
    {
        Lo = FMath::CeilToInt((Range.Min - Origin) / Step - Snap);
        Hi = FMath::FloorToInt((Range.Max - Origin) / Step + Snap);
        if (Lo <= Hi)
        {
            return Hi - Lo < MaxSide;
        }
    }
    const double Value = (Range.Min + Range.Max) * 0.5;
    Lo = Hi = FMath::FloorToInt((Value - Origin) / Step + Snap);
    Sub = Value - Origin - Lo * Step;
    return true;
}

// The farthest a plan of the object reaches from its pivot, over every choice at its largest scale and any yaw.
double Reach(const FObject& Object)
{
    double Most = 0.0;
    for (const FBox& Box : Object.LocalBoxes)
    {
        Most = FMath::Max(Most, FVector2D(FMath::Max(FMath::Abs(Box.Min.X), FMath::Abs(Box.Max.X)), FMath::Max(FMath::Abs(Box.Min.Y), FMath::Abs(Box.Max.Y))).Size());
    }
    return Most * Object.Scale.Max;
}

// About as many rules as the program grounds, at most (McpScenarioSolve.cpp): each instance's choice of point and the
// half-step cells it covers there, and each distance rule's rows marked from each point and carried along each row.
int64 GroundSize(const FProblem& Problem)
{
    const FSpec& Spec = Problem.Spec;
    int64 Size = 0;
    for (int32 A = 0; A < Spec.Objects.Num(); ++A)
    {
        const FObject& Object = Spec.Objects[A];
        const int64 Cells = Object.bMayOverlap ? 1 : FMath::Square(int64(2 * FMath::CeilToInt(Reach(Object) / (Problem.Step * 0.5)) + 2));
        Size += int64(Problem.Domains[A].Num()) * Object.CountMax() * Cells;
    }
    const auto Find = [&Spec](const FString& Id) { return Spec.Objects.IndexOfByPredicate([&Id](const FObject& Object) { return Object.Id == Id; }); };
    for (const FRequire& Rule : Spec.Requires)
    {
        const FDomain& A = Problem.Domains[Find(Rule.A)];
        const FDomain& B = Problem.Domains[Find(Rule.B)];
        const int64 Columns = (A.X1 - A.X0) + (B.X1 - B.X0) + 1, Rows = (A.Y1 - A.Y0) + (B.Y1 - B.Y0) + 1;
        Size += Rule.Min > 0.0 ? int64(A.Num()) * Rows + Rows * FMath::Square(2 * Columns) : 0;
        Size += Rule.Max < TNumericLimits<double>::Max() ? int64(A.Num()) * Rows * 2 + Rows * Columns * 6 : 0;
    }
    return Size;
}
} // namespace

FVector2D FProblem::At(int32 Object, int32 X, int32 Y, const FVector& Offset) const
{
    return Origin + FVector2D(Offset.X, Offset.Y) + FVector2D(X * Step, Y * Step) + Domains[Object].Sub;
}

bool Overlaps(const FPlan& A, const FVector2D& PA, const FPlan& B, const FVector2D& PB, double Slack)
{
    const double In = Touch + Slack;
    const FVector2D AMin = PA + A.Min + FVector2D(In, In), AMax = PA + A.Max - FVector2D(In, In);
    const FVector2D BMin = PB + B.Min + FVector2D(In, In), BMax = PB + B.Max - FVector2D(In, In);
    const bool bSolid = AMin.X <= AMax.X && AMin.Y <= AMax.Y && BMin.X <= BMax.X && BMin.Y <= BMax.Y;
    return bSolid && AMin.X <= BMax.X && BMin.X <= AMax.X && AMin.Y <= BMax.Y && BMin.Y <= AMax.Y;
}

bool Pose(const FSpec& Spec, FProblem& Out, FString& Error)
{
    Out = FProblem();
    Out.Spec = Spec;
    Out.Origin = FVector2D(Spec.Region.Min.X, Spec.Region.Min.Y);
    const FVector Size = Spec.Region.GetSize();
    Out.Step = Spec.LatticeCm > 0.0 ? Spec.LatticeCm : FMath::Max(1.0, FMath::Max(Size.X, Size.Y) / DefaultSide);
    for (const FObject& Object : Spec.Objects)
    {
        FDomain& Domain = Out.Domains.AddDefaulted_GetRef();
        if (!Axis(Object.X, Out.Origin.X, Out.Step, Domain.X0, Domain.X1, Domain.Sub.X) || !Axis(Object.Y, Out.Origin.Y, Out.Step, Domain.Y0, Domain.Y1, Domain.Sub.Y))
        {
            Error = FString::Printf(TEXT("Object '%s' spans more than %d lattice points of %.1f cm along a side: give a larger latticeCm."), *Object.Id, MaxSide, Out.Step);
            return false;
        }
    }
    const int64 Ground = GroundSize(Out);
    if (Ground > MaxGround)
    {
        Error = FString::Printf(TEXT("On a lattice of %.1f cm this scenario grounds up to %lld rules (at most %lld): give a larger latticeCm, fewer "
                                     "objects, or mayOverlap where overlaps do not matter."), Out.Step, Ground, MaxGround);
        return false;
    }
    return true;
}

bool Prepare(const FProblem& Problem, int32 Seed, const FVector& Offset, const FGround& Ground, double Deadline, FDraw& Out)
{
    const FSpec& Spec = Problem.Spec;
    Out = FDraw();
    Out.Seed = Seed;
    Out.Offset = Offset;
    FRandomStream Random(Seed);
    Out.Ground.SetNum(Spec.Objects.Num());
    int32 Traced = 0;
    for (int32 Index = 0; Index < Spec.Objects.Num(); ++Index)
    {
        const FObject& Object = Spec.Objects[Index];
        const int32 Choices = FMath::Max(1, Object.Meshes.Num() + Object.Classes.Num());
        for (int32 Instance = 0; Instance < Object.CountMax(); ++Instance)
        {
            FPlaced& Place = Out.Instances.AddDefaulted_GetRef();
            Place.Object = Index;
            Place.Instance = Instance;
            Place.Choice = Random.RandRange(0, Choices - 1);
            Place.Yaw = Object.Yaw.Draw(Random);
            Place.Scale = Object.Scale.Draw(Random);
            Place.Location.Z = Object.Z.Draw(Random) + Offset.Z;
            const FBox Local = Object.LocalBoxes.IsValidIndex(Place.Choice) ? Object.LocalBoxes[Place.Choice] : FBox(FVector(-Object.Radius), FVector(Object.Radius));
            const FBox Turned = Local.TransformBy(FTransform(FRotator(0.0, Place.Yaw, 0.0), FVector::ZeroVector, FVector(Place.Scale)));
            Place.Plan = {FVector2D(Turned.Min.X, Turned.Min.Y), FVector2D(Turned.Max.X, Turned.Max.Y)};
        }
        const FDomain& Domain = Problem.Domains[Index];
        for (int32 X = Domain.X0; Object.bOnGround && Object.CountMax() > 0 && X <= Domain.X1; ++X)
        {
            for (int32 Y = Domain.Y0; Y <= Domain.Y1; ++Y)
            {
                double Top = 0.0;
                if (Ground(Problem.At(Index, X, Y, Offset), Spec.Region.Max.Z + Offset.Z, Spec.Region.Min.Z + Offset.Z - Touch, Top))
                {
                    Out.Ground[Index].Add(FIntPoint(X, Y), Top);
                }
                if ((++Traced & 255) == 0 && FPlatformTime::Seconds() > Deadline)
                {
                    return false;
                }
            }
        }
    }
    return true;
}

TArray<FString> Check(const FProblem& Problem, const FDraw& Draw, const TArray<FPlaced>& Placed)
{
    const FSpec& Spec = Problem.Spec;
    TArray<FString> Broken;
    const auto Break = [&Broken](const FString& Label) { Broken.AddUnique(Label); };
    TArray<int32> Counts;
    Counts.SetNumZeroed(Spec.Objects.Num());
    for (const FPlaced& Place : Placed)
    {
        const FObject& Object = Spec.Objects[Place.Object];
        ++Counts[Place.Object];
        const FVector2D Where(Place.Location.X - Draw.Offset.X, Place.Location.Y - Draw.Offset.Y);
        const bool bInside = Where.X >= Object.X.Min - Tolerance && Where.X <= Object.X.Max + Tolerance && Where.Y >= Object.Y.Min - Tolerance &&
                             Where.Y <= Object.Y.Max + Tolerance;
        if (!bInside)
        {
            Break(FString::Printf(TEXT("range(%s)"), *Object.Id));
        }
        const double* Top = Draw.Ground[Place.Object].Find(Place.Point);
        const FBox& Local = Object.LocalBoxes.IsValidIndex(Place.Choice) ? Object.LocalBoxes[Place.Choice] : FBox(FVector(-Object.Radius), FVector(Object.Radius));
        if (Object.bOnGround && (!Top || !FMath::IsNearlyEqual(Place.Location.Z, *Top - Local.Min.Z * Place.Scale, Tolerance)))
        {
            Break(GroundLabel(Object));
        }
    }
    for (int32 Index = 0; Index < Spec.Objects.Num(); ++Index)
    {
        if (Counts[Index] < Spec.Objects[Index].CountMin() || Counts[Index] > Spec.Objects[Index].CountMax())
        {
            Break(CountLabel(Spec.Objects[Index]));
        }
    }
    for (int32 First = 0; First < Placed.Num(); ++First)
    {
        for (int32 Second = First + 1; Second < Placed.Num(); ++Second)
        {
            const FPlaced& A = Placed[First];
            const FPlaced& B = Placed[Second];
            const FObject& OA = Spec.Objects[A.Object];
            const FObject& OB = Spec.Objects[B.Object];
            const FVector2D PA(A.Location), PB(B.Location);
            if (!OA.bMayOverlap && !OB.bMayOverlap && Overlaps(A.Plan, PA, B.Plan, PB, Tolerance))
            {
                Break(OverlapLabel(A.Object <= B.Object ? OA : OB, A.Object <= B.Object ? OB : OA));
            }
            const double Apart = FVector2D::Distance(PA, PB);
            for (const FRequire& Rule : Spec.Requires)
            {
                const bool bPair = (OA.Id == Rule.A && OB.Id == Rule.B) || (OA.Id == Rule.B && OB.Id == Rule.A);
                if (bPair && (Apart < Rule.Min - Tolerance || Apart > Rule.Max + Tolerance))
                {
                    Break(Rule.Label());
                }
            }
        }
    }
    return Broken;
}
} // namespace McpScenario
