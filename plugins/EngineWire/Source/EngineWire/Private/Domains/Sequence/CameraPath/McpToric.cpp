// Copyright (c) 2025 EngineWire Contributors
//
// Toric space (McpToric.h).
#include "Domains/Sequence/CameraPath/McpToric.h"

namespace McpToric
{
namespace
{
// The frame round AB: U along it, Side level and to its right (seen from above), Up the rest of world up.
void Frame(const FVector& A, const FVector& B, FVector& OutU, FVector& OutSide, FVector& OutUp)
{
    OutU = (B - A).GetSafeNormal();
    FVector Up = FVector::UpVector - FVector::DotProduct(FVector::UpVector, OutU) * OutU;
    if (!Up.Normalize())
    {
        Up = FVector::ForwardVector - FVector::DotProduct(FVector::ForwardVector, OutU) * OutU;
        Up.Normalize();
    }
    OutUp = Up;
    OutSide = FVector::CrossProduct(OutUp, OutU); // right of A->B seen from above (left-handed world: z up)
}

// The rotation taking the pair (A, B) of unit vectors onto (A2, B2), which meet at the same angle.
FQuat Align(const FVector& A, const FVector& B, const FVector& A2, const FVector& B2)
{
    const auto Basis = [](const FVector& X, const FVector& Y) {
        const FVector E1 = (X + Y).GetSafeNormal();
        const FVector E2 = (X - Y).GetSafeNormal();
        return FMatrix(E1, E2, FVector::CrossProduct(E1, E2), FVector::ZeroVector);
    };
    const FMatrix From = Basis(A, B), To = Basis(A2, B2);
    return FQuat(From.GetTransposed() * To); // row vectors: v * From^T gives the frame coordinates, * To lands them
}
} // namespace

FVector RayOf(const FVector2D& Screen, const McpFrameShot::FLens& Lens)
{
    return FVector(1.0, Screen.X * Lens.TanHalfH, Screen.Y * Lens.TanHalfV).GetSafeNormal();
}

double Alpha(const FVector2D& ScreenA, const FVector2D& ScreenB, const McpFrameShot::FLens& Lens)
{
    return FMath::Acos(FMath::Clamp(FVector::DotProduct(RayOf(ScreenA, Lens), RayOf(ScreenB, Lens)), -1.0, 1.0));
}

FVector Position(const FVector& A, const FVector& B, double AlphaAngle, const FCoords& Coords)
{
    FVector U, Side, Up;
    Frame(A, B, U, Side, Up);
    const double D = FVector::Dist(A, B);
    const FVector Normal = FMath::Cos(Coords.Phi) * Side + FMath::Sin(Coords.Phi) * Up;
    const FVector Toward = FMath::Cos(Coords.Beta) * U + FMath::Sin(Coords.Beta) * Normal;
    // The law of sines in triangle ABC: the angle at C is alpha, at A beta, so |AC| = d sin(alpha + beta) / sin(alpha).
    return A + Toward * (D * FMath::Sin(AlphaAngle + Coords.Beta) / FMath::Max(FMath::Sin(AlphaAngle), 1e-6));
}

FQuat Orientation(const FVector& Camera, const FVector& A, const FVector& B, const FVector2D& ScreenA, const FVector2D& ScreenB,
                  const McpFrameShot::FLens& Lens)
{
    return Align(RayOf(ScreenA, Lens), RayOf(ScreenB, Lens), (A - Camera).GetSafeNormal(), (B - Camera).GetSafeNormal());
}

FCoords CoordsOf(const FVector& Camera, const FVector& A, const FVector& B)
{
    FVector U, Side, Up;
    Frame(A, B, U, Side, Up);
    const FVector ToCamera = (Camera - A).GetSafeNormal();
    FCoords Out;
    Out.Beta = FMath::Acos(FMath::Clamp(FVector::DotProduct(ToCamera, U), -1.0, 1.0));
    const FVector Across = ToCamera - FVector::DotProduct(ToCamera, U) * U;
    Out.Phi = FMath::Atan2(FVector::DotProduct(Across, Up), FVector::DotProduct(Across, Side));
    return Out;
}
} // namespace McpToric
