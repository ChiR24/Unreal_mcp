// Copyright (c) 2025 EngineWire Contributors
// A piece set facing another, turned from its quarter turn to point straight at the other's centre (McpInterior.h, Aim).
#include "Domains/Environment/Interiors/McpInterior.h"

namespace McpInterior
{
namespace
{
constexpr double MostTurn = 0.25 * DOUBLE_PI; // a quarter turn's half: the facing the solver held is within it
constexpr double LeastTurn = 0.5 * DOUBLE_PI / 180.0;

bool InRoom(const FRoom& Room, const McpBoxSat::FFootprint& Foot)
{
    const FVector2D X(FMath::Cos(Foot.Yaw), FMath::Sin(Foot.Yaw)), Y(-X.Y, X.X);
    for (const double I : {-1.0, 1.0})
    {
        for (const double J : {-1.0, 1.0})
        {
            const FVector2D P = Foot.Center + X * (I * Foot.Half.X) + Y * (J * Foot.Half.Y);
            if (P.X < Room.Min.X - 0.01 || P.Y < Room.Min.Y - 0.01 || P.X > Room.Max.X + 0.01 || P.Y > Room.Max.Y + 0.01) return false;
        }
    }
    return true;
}

// The floor a person stands on to use it: a walkway deep before its front, as wide as it.
McpBoxSat::FFootprint FrontZone(const McpBoxSat::FFootprint& Foot, double Walkway)
{
    McpBoxSat::FFootprint Zone = Foot;
    Zone.Center += FVector2D(FMath::Cos(Foot.Yaw), FMath::Sin(Foot.Yaw)) * (Foot.Half.X + 0.5 * Walkway);
    Zone.Half.X = 0.5 * Walkway;
    return Zone;
}
} // namespace

void Aim(const FLayoutSpec& Spec, TArray<FPose>& Chosen)
{
    if (Chosen.Num() != Spec.Items.Num()) return;
    for (const FRelation& Rel : Spec.Relations)
    {
        const int32 S = Rel.Subject, O = Rel.Object;
        if (Rel.Kind != TEXT("facing") || !Chosen.IsValidIndex(S) || !Chosen.IsValidIndex(O) || S == O) continue;
        // A piece at a wall or in a corner keeps its back flush with the wall.
        if (Spec.Items[S].Place == EPlace::Wall || Spec.Items[S].Place == EPlace::Corner) continue;
        const FVector2D To = Chosen[O].Foot.Center - Chosen[S].Foot.Center;
        if (To.IsNearlyZero()) continue;
        const double Turn = FMath::FindDeltaAngleRadians(Chosen[S].Foot.Yaw, FMath::Atan2(To.Y, To.X));
        if (FMath::Abs(Turn) < LeastTurn || FMath::Abs(Turn) > MostTurn) continue;
        McpBoxSat::FFootprint Foot = Chosen[S].Foot;
        Foot.Yaw += Turn;
        // Turned, it must still hold all the layout held: in the room, clear of every other piece, obstacle and door's
        // clearance, its front's floor as clear (when it is reached at its front), and near what it was asked near.
        bool bHolds = InRoom(Spec.Room, Foot) && (!Spec.Items[S].bFront || InRoom(Spec.Room, FrontZone(Foot, Spec.Room.WalkwayCm)));
        TArray<McpBoxSat::FFootprint> Others = Spec.Obstacles;
        for (const FDoor& Door : Spec.Room.Doors) Others.Add(Spec.Room.DoorZone(Door));
        for (int32 K = 0; K < Chosen.Num(); ++K)
        {
            if (K != S) Others.Add(Chosen[K].Foot);
            // The other pieces' fronts stay as clear of it as the layout left them (a chair pulled up into a desk's).
            if (K == S || !Spec.Items[K].bFront) continue;
            const McpBoxSat::FFootprint Theirs = FrontZone(Chosen[K].Foot, Spec.Room.WalkwayCm);
            bHolds = bHolds && McpBoxSat::Depth(Foot, Theirs) <= McpBoxSat::Depth(Chosen[S].Foot, Theirs) + 0.01;
        }
        for (const McpBoxSat::FFootprint& Other : Others)
        {
            bHolds = bHolds && McpBoxSat::Separation(Foot, Other) >= -0.01;
            if (Spec.Items[S].bFront) bHolds = bHolds && McpBoxSat::Separation(FrontZone(Foot, Spec.Room.WalkwayCm), Other) >= -0.01;
        }
        for (const FRelation& Near : Spec.Relations)
        {
            const int32 Other = Near.Subject == S ? Near.Object : Near.Object == S ? Near.Subject : INDEX_NONE;
            if (Near.Kind == TEXT("near") && Chosen.IsValidIndex(Other)) bHolds = bHolds && McpBoxSat::Separation(Foot, Chosen[Other].Foot) <= Near.Within;
        }
        if (bHolds) Chosen[S].Foot = Foot;
    }
}
} // namespace McpInterior
