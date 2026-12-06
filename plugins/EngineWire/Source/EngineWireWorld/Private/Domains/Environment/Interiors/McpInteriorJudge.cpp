// Copyright (c) 2025 EngineWire Contributors
//
// audit_interior's rules (McpInterior.h), on pieces as they stand: each lies inside the room, no two share space
// unless one rests on the other, each stands on the floor or on a piece under it, and no door's clearance is covered.
// Whether a person walks to each piece is the nav mesh's to say (NavReach, McpInteriorLoop.cpp), not a grid's.

#include "Domains/Environment/Interiors/McpInterior.h"

namespace McpInterior
{
namespace
{
constexpr double Grace = 1.0;     // cm two pieces may share or a piece may stand outside
constexpr double Rests = 3.0;     // cm between a bottom and what it stands on
constexpr double BarsBelow = 200.0; // cm over the floor under which a piece's bottom bars the way: a person walks under it only above door height

FVector2D Local(const McpBoxSat::FFootprint& Foot, const FVector2D& Point)
{
    const FVector2D D = Point - Foot.Center;
    const double C = FMath::Cos(Foot.Yaw), S = FMath::Sin(Foot.Yaw);
    return FVector2D(D.X * C + D.Y * S, -D.X * S + D.Y * C);
}
} // namespace

McpBoxSat::FFootprint FRoom::Footprint() const
{
    McpBoxSat::FFootprint Out;
    Out.Center = 0.5 * (Min + Max);
    Out.Half = 0.5 * (Max - Min);
    return Out;
}

FDoor FRoom::DoorAt(const FVector2D& Point, double Width) const
{
    const double Gaps[4] = {Point.X - Min.X, Max.X - Point.X, Point.Y - Min.Y, Max.Y - Point.Y};
    int32 Wall = 0;
    for (int32 Index = 1; Index < 4; ++Index)
    {
        Wall = FMath::Abs(Gaps[Index]) < FMath::Abs(Gaps[Wall]) ? Index : Wall;
    }
    FDoor Door;
    Door.Width = Width;
    const FVector2D Along(FMath::Clamp(Point.X, Min.X, Max.X), FMath::Clamp(Point.Y, Min.Y, Max.Y));
    Door.Center = Wall == 0 ? FVector2D(Min.X, Along.Y) : Wall == 1 ? FVector2D(Max.X, Along.Y) : Wall == 2 ? FVector2D(Along.X, Min.Y) : FVector2D(Along.X, Max.Y);
    Door.Inward = Wall == 0 ? FVector2D(1, 0) : Wall == 1 ? FVector2D(-1, 0) : Wall == 2 ? FVector2D(0, 1) : FVector2D(0, -1);
    return Door;
}

McpBoxSat::FFootprint FRoom::DoorZone(const FDoor& Door) const
{
    McpBoxSat::FFootprint Out;
    Out.Center = Door.Center + Door.Inward * (0.5 * DoorClearCm);
    Out.Half = FVector2D(0.5 * DoorClearCm, 0.5 * Door.Width);
    Out.Yaw = FMath::Atan2(Door.Inward.Y, Door.Inward.X);
    return Out;
}

McpBoxSat::FFootprint FRoom::Landing(const FDoor& Door) const
{
    const FVector2D Along(FMath::Abs(Door.Inward.Y), FMath::Abs(Door.Inward.X));
    const double Wide = FMath::Max(Door.Width, WalkwayCm);
    const double Lo = FVector2D::DotProduct(Min, Along) + 0.5 * Wide, Hi = FVector2D::DotProduct(Max, Along) - 0.5 * Wide;
    const double Mid = FVector2D::DotProduct(Door.Center, Along);
    McpBoxSat::FFootprint Out;
    Out.Center = Door.Center + Along * ((Lo <= Hi ? FMath::Clamp(Mid, Lo, Hi) : 0.5 * (Lo + Hi)) - Mid) + Door.Inward * (0.5 * WalkwayCm);
    Out.Half = FVector2D(0.5 * WalkwayCm, 0.5 * Wide);
    Out.Yaw = FMath::Atan2(Door.Inward.Y, Door.Inward.X);
    return Out;
}

bool Contains(const McpBoxSat::FFootprint& Foot, const FVector2D& Point, double Grow)
{
    const FVector2D In = Local(Foot, Point);
    return FMath::Abs(In.X) <= Foot.Half.X + Grow && FMath::Abs(In.Y) <= Foot.Half.Y + Grow;
}

void FVerdict::Note(const FString& Rule, bool bHolds, const FString& Where)
{
    FIntPoint& Count = Tally.FindOrAdd(Rule, FIntPoint(0, 0));  // FIntPoint() is uninitialised on UE 5.0
    ++Count.X;
    if (!bHolds)
    {
        ++Count.Y;
        if (Violations.Num() < 50) Violations.Emplace(Rule, Where);
    }
}

FVerdict Judge(const FRoom& Room, const TArray<FPiece>& Pieces)
{
    FVerdict Out;
    for (const TCHAR* Rule : {TEXT("inside"), TEXT("overlap"), TEXT("supported"), TEXT("doors")}) Out.Tally.Add(Rule, FIntPoint(0, 0));
    const McpBoxSat::FFootprint Floor = Room.Footprint();
    const auto OnFloor = [&Room](const FPiece& Piece) { return FMath::Abs(Piece.Bottom - Room.FloorZ) <= Rests; };
    for (int32 A = 0; A < Pieces.Num(); ++A)
    {
        const FPiece& P = Pieces[A];
        if (P.bObstacle) continue;
        const double Out_ = McpBoxSat::Outside(P.Foot, Floor);
        Out.Note(TEXT("inside"), Out_ <= Grace && P.Top <= Room.FloorZ + Room.Height + Grace,
                 Out_ > Grace ? FString::Printf(TEXT("'%s' reaches %.0f cm outside the room"), *P.Name, Out_)
                              : FString::Printf(TEXT("'%s' is taller than the room"), *P.Name));
        bool bSupported = OnFloor(P);
        for (int32 B = 0; B < Pieces.Num() && !bSupported; ++B)
        {
            bSupported = B != A && FMath::Abs(P.Bottom - Pieces[B].Top) <= Rests && Contains(Pieces[B].Foot, P.Foot.Center);
        }
        Out.Note(TEXT("supported"), bSupported, P.Bottom < Room.FloorZ - Rests ? FString::Printf(TEXT("'%s' sinks %.0f cm into the floor"), *P.Name, Room.FloorZ - P.Bottom)
                                                                               : FString::Printf(TEXT("'%s' stands on nothing: its bottom is %.0f cm over the floor"), *P.Name, P.Bottom - Room.FloorZ));
        for (int32 B = A + 1; B < Pieces.Num(); ++B)
        {
            const double Depth = McpBoxSat::Depth(P.Foot, Pieces[B].Foot);
            const double Shared = FMath::Min(P.Top, Pieces[B].Top) - FMath::Max(P.Bottom, Pieces[B].Bottom);
            Out.Note(TEXT("overlap"), Depth <= Grace || Shared <= Grace, FString::Printf(TEXT("'%s' and '%s' overlap by %.0f cm"), *P.Name, *Pieces[B].Name, Depth));
        }
        bool bClear = true;
        for (const FDoor& Door : Room.Doors)
        {
            bClear &= P.Bottom >= Room.FloorZ + BarsBelow || McpBoxSat::Depth(P.Foot, Room.DoorZone(Door)) <= Grace;
        }
        Out.Note(TEXT("doors"), bClear, FString::Printf(TEXT("'%s' stands in a door's %.0f cm clearance"), *P.Name, Room.DoorClearCm));
    }
    return Out;
}
} // namespace McpInterior
