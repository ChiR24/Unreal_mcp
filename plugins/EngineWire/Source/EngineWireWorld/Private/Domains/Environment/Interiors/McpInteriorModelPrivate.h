// Copyright (c) 2025 EngineWire Contributors
// The CP-SAT model of a layout as McpInteriorModel.cpp builds it, for McpInteriorSolve.cpp to solve and read.
#pragma once

#include "Domains/Environment/Interiors/McpInterior.h"
#include "Foundation/Solvers/CpSat/McpCpSat.h"

namespace McpInterior
{
// The walk's grid (McpInteriorWalk.cpp): the floor as cells, a person standing on a block of K x K cells a walkway wide.
struct FWalk
{
    int32 C = 0, K = 0, NX = 0, NY = 0, BX = 0, BY = 0; // cell cm; cells a block side; cells; blocks
    TArray<bool> Open;     // per cell: no obstacle on it and floor a door reaches
    TArray<bool> InDoor;   // per cell: meets a door's clearance box
    TArray<bool> Door;     // per block: within a door's landing, where a walk begins
    TArray<FIntRect> Landings; // per door: its landing on whole cells, a block deep, kept clear while doors holds
    bool IsOn() const { return BX > 0 && BY > 0; }
    FIntRect Cell(int32 X, int32 Y, int32 W, int32 D) const { return FIntRect(X * C, Y * C, FMath::Min((X + 1) * C, W), FMath::Min((Y + 1) * C, D)); }
    static bool Meets(const FIntRect& A, const FIntRect& B) { return A.Min.X < B.Max.X && B.Min.X < A.Max.X && A.Min.Y < B.Max.Y && B.Min.Y < A.Max.Y; }
    /** A block's box: its K by K cells, cut at the room's sides. */
    FIntRect Block(int32 B, int32 W, int32 D) const
    {
        const int32 X = B % BX * C, Y = B / BX * C;
        return FIntRect(X, Y, FMath::Min(X + K * C, W), FMath::Min(Y + K * C, D));
    }
    /** Fn(cell) for each cell of a block. */
    template <typename FCellFn>
    void ForCells(int32 Block, FCellFn&& Fn) const
    {
        const int32 X = Block % BX, Y = Block / BX;
        for (int32 DY = 0; DY < K; ++DY)
        {
            for (int32 DX = 0; DX < K; ++DX) Fn((Y + DY) * NX + X + DX);
        }
    }
};

// A cut-set the walk found (a logic-based Benders cut): item Item's front was not reached from the blocks walked, so
// either one of Exits (blocks next to that floor, or doors, stood on by nothing then) is stood on, or its front meets
// Inside (that floor, as rectangles), or its reach rule does not hold.
struct FWalkCut
{
    int32 Item = INDEX_NONE;
    TArray<int32> Exits;
    TArray<FIntRect> Inside;
};

struct FBuilt
{
    McpCpSat::FModel M;
    int32 W = 0, D = 0;               // the room in whole cm
    TArray<FIntPoint> Size;           // per item: depth (along its front) and width, whole cm
    TArray<int32> X, Y;               // per item: its box's corner
    TArray<TArray<int32>> R;          // per item: its four turn literals
    TArray<int32> Odd;                // per item: turned a quarter or three quarters
    TArray<FString> Rules;            // fit, doors, place(i), reach(i), relation(k)
    TArray<int32> RuleLiterals;
    McpCpSat::FExpr Cost;             // the soft goals, in half centimetres
    TArray<int32> Solid;              // per item: its box as intervals always present (x, then y, interleaved)
    TArray<int32> ReachOf;            // per item: its reach rule's literal
    int32 SymmetryOrders = 0;         // orders laid between interchangeable items
    TArray<TArray<int32>> Zone;       // per item: the box a walkway deep it is reached in: min x, max x, min y, max y
    TMap<int32, int32> Stand;         // per block a cut needs: all its cells free
    McpCpSat::FExpr Sx(int32 Item) const; // its size along x and y at the turn it takes
    McpCpSat::FExpr Sy(int32 Item) const;
};

/** E plus By times S. */
inline McpCpSat::FExpr Plus(McpCpSat::FExpr E, const McpCpSat::FExpr& S, int64 By = 1)
{
    for (int32 V = 0; V < S.Vars.Num(); ++V) E.Add(S.Vars[V], S.Coeffs[V] * By);
    E.Offset += S.Offset * By;
    return E;
}
FIntPoint SizeOf(const FItem& Item);
/** Interchangeable items (alike in size, look, place and access, and swapped by the relations onto themselves) laid in
    one order of their corners, so the solver does not search every permutation of the same layout (McpInteriorRelations.cpp). */
void BreakSymmetry(FBuilt& B, const FLayoutSpec& Spec);
/** The whole-cm box a world footprint covers, clamped to the room. */
FIntRect BoxOf(const FBuilt& B, const FLayoutSpec& Spec, const McpBoxSat::FFootprint& Foot);
/** The walk's grid for the room (McpInteriorWalk.cpp); off when there is no door or no item. */
FWalk WalkGrid(const FLayoutSpec& Spec, int32 W, int32 D);
/** The cells the cuts need as free(c), as boxes present while free: those off a door's clearance go in FitX/FitY. */
void AddWalkCells(FBuilt& B, const FLayoutSpec& Spec, const FWalk& Walk, const TArray<FWalkCut>& Cuts, TArray<int32>& FitX, TArray<int32>& FitY);
/** The cut-sets, once the items' front zones are in the model. */
void AddWalkCuts(FBuilt& B, const FWalk& Walk, const TArray<FWalkCut>& Cuts);
/** The walk on a solution: true when a person walks from a door to every reach(i) item's front; else a cut per item not. */
bool Walks(const FBuilt& B, const FLayoutSpec& Spec, const FWalk& Walk, const McpCpSat::FResult& R, TArray<FWalkCut>& OutCuts);
FBuilt Build(const FLayoutSpec& Spec, const TArray<FCut>& Cuts, const FWalk& Walk = FWalk(), const TArray<FWalkCut>& WalkCuts = {});
/** relation(k) for each of Spec.Relations, with its soft cost (McpInteriorRelations.cpp). */
void AddRelations(FBuilt& B, const FLayoutSpec& Spec);
/** facing's rows at turn Q, each an expression held at or above its bound while the subject takes that turn; OutMid how
    far its centre line runs off the other's centre, doubled (McpInteriorRelations.cpp). */
TArray<TPair<McpCpSat::FExpr, int64>> FacingRows(const FBuilt& B, const FRelation& Rel, int32 Q, McpCpSat::FExpr& OutMid);
/** Spec.Break's negation, when set: the relation or place broken (McpInteriorEntail.cpp). */
void AddBreak(FBuilt& B, const FLayoutSpec& Spec);
} // namespace McpInterior
