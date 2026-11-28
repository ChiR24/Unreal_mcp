// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Sequence/Planner/McpFrameShot.h"

// Toric space (Lino and Christie, "Intuitive and efficient camera control with the toric space", SIGGRAPH 2015): every
// camera that sees two points A and B at two given places on screen stands on one spindle torus round AB, and is named
// by two angles on it. The screen places fix alpha, the angle the camera sees between A and B; beta is the angle at A
// between AB and AC, in (0, pi - alpha), so beta near 0 stands near B and near pi - alpha near A; phi turns the plane
// of the triangle round AB, 0 level on the right of A->B (seen from above), pi/2 straight above. The rotation that
// puts A and B exactly on their screen places is then unique: it maps the lens's two rays onto the two world
// directions, which meet at the same angle alpha.
namespace McpToric
{
struct FCoords
{
    double Beta = 0.0; // radians, (0, pi - alpha)
    double Phi = 0.0;  // radians, round AB
};

/** The lens's ray through a screen point (-1..1 each way, +y up), camera space (x forward, y right, z up). */
FVector RayOf(const FVector2D& Screen, const McpFrameShot::FLens& Lens);

/** The angle the camera sees between A and B when they sit at ScreenA and ScreenB. */
double Alpha(const FVector2D& ScreenA, const FVector2D& ScreenB, const McpFrameShot::FLens& Lens);

/** Where the camera stands for Coords round A and B at Alpha. */
FVector Position(const FVector& A, const FVector& B, double Alpha, const FCoords& Coords);

/** The rotation that puts A at ScreenA and B at ScreenB from Camera (exact when Camera is on the torus for them). */
FQuat Orientation(const FVector& Camera, const FVector& A, const FVector& B, const FVector2D& ScreenA, const FVector2D& ScreenB,
                  const McpFrameShot::FLens& Lens);

/** The toric coordinates of a camera standing at Camera round A and B (its beta from the triangle, its phi round AB). */
FCoords CoordsOf(const FVector& Camera, const FVector& A, const FVector& B);
} // namespace McpToric
