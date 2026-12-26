// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "HardSurface/McpHardSurfaceBuilder.h"

// The parts of a hard-surface program that are swept: a plate with rounded corners and rims (a prism), a profile turned
// about its axis (a lathe), a tube along a curve. Each is what its mesh is: the proof holds the model to that surface, as
// it does for a cage.
namespace McpHardSurface
{
/** A simple polygon, counter-clockwise, its corners rounded by a radius, less where an edge has no room for it. */
class FOutline
{
public:
	/** Deepest: the farthest in At will be asked for. bTurned: X is the distance from an axis, and a corner on it stays. */
	FOutline(const TArray<FVector2d>& Polygon, double Radius, double Tolerance, double HardAngleDeg, double Deepest = 0.0, bool bTurned = false);
	/** The outline with every side Depth farther in: the same number of points at every depth, in the same order. */
	TArray<FVector2d> At(double Depth) const;
	/** How far in it can go, Want at most, before a side is used up or the outline crosses itself. */
	double Room(double Want) const;

private:
	struct FCorner
	{
		FVector2d Point, In, Out; // the corner, and the directions of the sides that lead to it and from it
		FVector2d Miter = FVector2d::ZeroVector; // how it moves for each cm the sides go in
		double Turn = 0.0, HalfTan = 0.0, Radius = 0.0;
		int32 Steps = 0; // 0: a sharp corner, one point
		// The rounding keeps its middle: an outer corner's shrinks as the outline goes in, to a sharp one, an inner one's grows.
		double RadiusAt(double Depth) const { return Steps == 0 ? 0.0 : FMath::Max(0.0, Radius + (Turn > 0.0 ? -Depth : Depth)); }
	};
	bool Fits(double Depth) const;
	TArray<FCorner> Corners;
	bool bSpike = false; // a side folds back on the one before: it has no inside to go to
};

/** The triangles that fill a polygon, as its points' numbers; false when it crosses itself. */
bool FillPolygon(const TArray<FVector2d>& Polygon, TArray<FIntVector>& OutTriangles);

/** A prism, lathe or tube part's mesh in its own space; empty with OutError when it has no such shape. */
McpSpatial::FMesh MakeSwept(const FPart& Part, double Tolerance, double HardAngleDeg, FString& OutError);
/** The triangles of that mesh, counted without making it (a rounded corner used up by a rim leaves a few less). */
int64 SweptTriangles(const FPart& Part, double Tolerance, double HardAngleDeg);

// McpHsTube.cpp, for the two above
McpSpatial::FMesh MakeTube(const FPart& Part, double Tolerance, double HardAngleDeg, FString& OutError);
int64 TubeTriangles(const FPart& Part, double Tolerance, double HardAngleDeg);
} // namespace McpHardSurface
