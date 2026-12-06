#include "Domains/Texture/McpVectorShapes.h"

#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

namespace McpVectorShapes
{
static bool ReadPoint(const TSharedPtr<FJsonValue>& Value, FVector2D& Out)
{
    const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
    if (Value.IsValid() && Value->TryGetArray(Arr) && Arr && Arr->Num() == 2)
    {
        Out = FVector2D((*Arr)[0]->AsNumber(), (*Arr)[1]->AsNumber());
        return true;
    }
    const TSharedPtr<FJsonObject>* Obj = nullptr;
    if (Value.IsValid() && Value->TryGetObject(Obj) && Obj && Obj->IsValid())
    {
        double X = 0, Y = 0;
        if ((*Obj)->TryGetNumberField(TEXT("x"), X) && (*Obj)->TryGetNumberField(TEXT("y"), Y)) { Out = FVector2D(X, Y); return true; }
    }
    return false;
}

static double SegmentDistance(const FVector2D& P, const FVector2D& A, const FVector2D& B)
{
    const FVector2D AB = B - A;
    const double T = FMath::Clamp(FVector2D::DotProduct(P - A, AB) / FMath::Max(AB.SizeSquared(), 1e-12), 0.0, 1.0);
    return FVector2D::Distance(P, A + AB * T);
}

// Signed distance to a closed outline (negative inside, even-odd), or unsigned distance to an open path.
static double PathDistance(const FVector2D& P, const TArray<FVector2D>& Pts, bool bClosed)
{
    double D = TNumericLimits<double>::Max();
    bool bInside = false;
    const int32 N = Pts.Num();
    const int32 Edges = bClosed ? N : N - 1;
    for (int32 I = 0; I < Edges; ++I)
    {
        const FVector2D& A = Pts[I];
        const FVector2D& B = Pts[(I + 1) % N];
        D = FMath::Min(D, SegmentDistance(P, A, B));
        if (bClosed && ((A.Y > P.Y) != (B.Y > P.Y)) && (P.X < (B.X - A.X) * (P.Y - A.Y) / (B.Y - A.Y) + A.X)) bInside = !bInside;
    }
    return bClosed && bInside ? -D : D;
}

double ShapeDistance(const FVecShape& S, const FVector2D& P)
{
    if (S.Type == TEXT("circle")) return FVector2D::Distance(P, S.Center) - S.Radii.X;
    if (S.Type == TEXT("ring")) return FMath::Abs(FVector2D::Distance(P, S.Center) - S.Radii.X) - S.Thickness * 0.5;
    if (S.Type == TEXT("ellipse"))
    {
        // Inigo Quilez's bound for an ellipse: close to exact near the edge, which is all coverage reads.
        const FVector2D Q = P - S.Center;
        const double K0 = FVector2D(Q.X / S.Radii.X, Q.Y / S.Radii.Y).Size();
        const double K1 = FVector2D(Q.X / (S.Radii.X * S.Radii.X), Q.Y / (S.Radii.Y * S.Radii.Y)).Size();
        return K1 > 1e-12 ? K0 * (K0 - 1.0) / K1 : -FMath::Min(S.Radii.X, S.Radii.Y);
    }
    if (S.Type == TEXT("rect"))
    {
        const double R = FMath::Min(S.Corner, FMath::Min(S.Radii.X, S.Radii.Y));
        const FVector2D Q = (P - S.Center).GetAbs() - (S.Radii - FVector2D(R, R));
        return FVector2D(FMath::Max(Q.X, 0.0), FMath::Max(Q.Y, 0.0)).Size() + FMath::Min(FMath::Max(Q.X, Q.Y), 0.0) - R;
    }
    return PathDistance(P, S.Points, S.bClosed);
}

static FVector2D RotateAbout(const FVector2D& P, const FVector2D& C, double CosA, double SinA)
{
    const FVector2D D = P - C;
    return C + FVector2D(D.X * CosA - D.Y * SinA, D.X * SinA + D.Y * CosA);
}

// One shape from its JSON, its outline worked out once (regular polygons, stars and rotations become points).
bool ParseShape(const TSharedPtr<FJsonObject>& J, int32 Index, FVecShape& S, FString& OutError)
{
    S.Type = GetJsonStringField(J, TEXT("type")).ToLower();
    const auto Num = [&J](const TCHAR* F, double D) { return GetJsonNumberField(J, F, D); };
    const double Rotation = Num(TEXT("rotation"), 0.0);
    TArray<FVector2D> Raw;
    const TArray<TSharedPtr<FJsonValue>>* PointsArr = nullptr;
    if (J->TryGetArrayField(TEXT("points"), PointsArr) && PointsArr)
    {
        for (const TSharedPtr<FJsonValue>& V : *PointsArr)
        {
            FVector2D Pt;
            if (!ReadPoint(V, Pt)) { OutError = FString::Printf(TEXT("shapes[%d].points: each point is [x, y] or {x, y}."), Index); return false; }
            Raw.Add(Pt);
        }
    }
    S.Center = FVector2D(Num(TEXT("cx"), 50.0), Num(TEXT("cy"), 50.0));
    if (S.Type == TEXT("circle") || S.Type == TEXT("ring"))
    {
        S.Radii = FVector2D(Num(TEXT("r"), 10.0));
        S.Thickness = Num(TEXT("thickness"), 4.0);
        if (S.Radii.X <= 0.0 || (S.Type == TEXT("ring") && S.Thickness <= 0.0)) { OutError = FString::Printf(TEXT("shapes[%d]: r (and a ring's thickness) must be above 0."), Index); return false; }
    }
    else if (S.Type == TEXT("ellipse"))
    {
        S.Radii = FVector2D(Num(TEXT("rx"), 10.0), Num(TEXT("ry"), 10.0));
        if (S.Radii.X <= 0.0 || S.Radii.Y <= 0.0) { OutError = FString::Printf(TEXT("shapes[%d]: rx and ry must be above 0."), Index); return false; }
    }
    else if (S.Type == TEXT("rect"))
    {
        const double W = Num(TEXT("width"), 10.0), H = Num(TEXT("height"), 10.0);
        if (W <= 0.0 || H <= 0.0) { OutError = FString::Printf(TEXT("shapes[%d]: width and height must be above 0."), Index); return false; }
        S.Center = FVector2D(Num(TEXT("x"), 0.0) + W * 0.5, Num(TEXT("y"), 0.0) + H * 0.5);
        S.Radii = FVector2D(W * 0.5, H * 0.5);
        S.Corner = FMath::Max(0.0, Num(TEXT("radius"), 0.0));
        if (!FMath::IsNearlyZero(Rotation))
        {
            // A turned rectangle is drawn as its outline; its rounded corners stay rounded only unturned.
            const FVector2D C = S.Center, E = S.Radii;
            Raw = {C + FVector2D(-E.X, -E.Y), C + FVector2D(E.X, -E.Y), C + FVector2D(E.X, E.Y), C + FVector2D(-E.X, E.Y)};
            S.Type = TEXT("polygon");
        }
    }
    else if (S.Type == TEXT("regular") || S.Type == TEXT("star"))
    {
        // A star's count is its points (default 5); a regular polygon's sides its corners (default 6).
        const int32 Count = S.Type == TEXT("star") ? FMath::Clamp(static_cast<int32>(Num(TEXT("count"), 5)), 3, 64)
                                                   : FMath::Clamp(static_cast<int32>(Num(TEXT("sides"), 6)), 3, 64);
        const double R = Num(TEXT("r"), 10.0);
        const double Inner = S.Type == TEXT("star") ? Num(TEXT("innerRadius"), R * 0.45) : R;
        if (R <= 0.0 || Inner <= 0.0) { OutError = FString::Printf(TEXT("shapes[%d]: r (and a star's innerRadius) must be above 0."), Index); return false; }
        const int32 Verts = S.Type == TEXT("star") ? Count * 2 : Count;
        for (int32 I = 0; I < Verts; ++I)
        {
            // The first point straight up, as an icon is drawn.
            const double A = -HALF_PI + TWO_PI * I / Verts;
            const double Rad = (S.Type == TEXT("star") && (I % 2)) ? Inner : R;
            Raw.Add(S.Center + FVector2D(FMath::Cos(A), FMath::Sin(A)) * Rad);
        }
        S.Type = TEXT("polygon");
    }
    else if (S.Type == TEXT("polygon") || S.Type == TEXT("line") || S.Type == TEXT("polyline"))
    {
        if (S.Type == TEXT("line"))
        {
            FVector2D A, B;
            if (Raw.Num() == 0)
            {
                A = FVector2D(Num(TEXT("x1"), 0.0), Num(TEXT("y1"), 0.0));
                B = FVector2D(Num(TEXT("x2"), 0.0), Num(TEXT("y2"), 0.0));
                Raw = {A, B};
            }
        }
        const int32 MinPts = S.Type == TEXT("polygon") ? 3 : 2;
        if (Raw.Num() < MinPts || Raw.Num() > 1024)
        {
            OutError = FString::Printf(TEXT("shapes[%d]: a %s takes %d to 1024 points."), Index, *S.Type, MinPts);
            return false;
        }
        S.bClosed = S.Type == TEXT("polygon");
        if (Raw.Num())
        {
            FBox2D B(ForceInit);
            for (const FVector2D& Pt : Raw) B += Pt;
            S.Center = B.GetCenter();
        }
    }
    else
    {
        OutError = FString::Printf(TEXT("shapes[%d].type '%s' is none of circle, ellipse, rect, ring, polygon, regular, star, line, polyline."), Index, *S.Type);
        return false;
    }
    if (Raw.Num())
    {
        const double A = FMath::DegreesToRadians(Rotation);
        const double CosA = FMath::Cos(A), SinA = FMath::Sin(A);
        S.Points.Reset(Raw.Num());
        for (const FVector2D& Pt : Raw) S.Points.Add(FMath::IsNearlyZero(Rotation) ? Pt : RotateAbout(Pt, S.Center, CosA, SinA));
    }
    else if (S.Type == TEXT("ellipse") && !FMath::IsNearlyZero(Rotation))
    {
        // A turned ellipse becomes a 96-point outline.
        const double A = FMath::DegreesToRadians(Rotation);
        for (int32 I = 0; I < 96; ++I)
        {
            const double T = TWO_PI * I / 96.0;
            S.Points.Add(RotateAbout(S.Center + FVector2D(FMath::Cos(T) * S.Radii.X, FMath::Sin(T) * S.Radii.Y), S.Center, FMath::Cos(A), FMath::Sin(A)));
        }
        S.Type = TEXT("polygon");
        S.bClosed = true;
    }

    S.bHasFill = ReadColorValue(J->TryGetField(TEXT("fill")), S.Fill);
    S.bHasFillTo = ReadColorValue(J->TryGetField(TEXT("fillTo")), S.FillTo);
    S.GradientAngle = Num(TEXT("gradientAngle"), 90.0);
    S.bHasStroke = ReadColorValue(J->TryGetField(TEXT("stroke")), S.Stroke);
    S.StrokeWidth = FMath::Max(0.0, Num(TEXT("strokeWidth"), S.bHasStroke ? 1.0 : 0.0));
    S.Opacity = FMath::Clamp(Num(TEXT("opacity"), 1.0), 0.0, 1.0);
    S.bErase = GetJsonStringField(J, TEXT("blend")).Equals(TEXT("erase"), ESearchCase::IgnoreCase);
    // A line or polyline has no inside: its stroke is what draws (fill, when given, is its colour).
    if (!S.bClosed && !S.bHasStroke && S.bHasFill)
    {
        S.bHasStroke = true;
        S.Stroke = S.Fill;
        S.StrokeWidth = FMath::Max(S.StrokeWidth, Num(TEXT("strokeWidth"), 2.0));
    }
    if (!S.bClosed) S.bHasFill = false;
    // A stroke 0 wide draws no pixel: counted as one, a stroke-only shape passed here and was then reported as lying
    // outside the viewBox.
    if (S.StrokeWidth <= 0.0) S.bHasStroke = false;
    if (!S.bHasFill && !S.bHasStroke && !S.bErase)
    {
        OutError = FString::Printf(TEXT("shapes[%d] draws nothing: give it a fill, a stroke (with strokeWidth), or blend \"erase\"."), Index);
        return false;
    }
    if (S.bErase && !S.bHasFill && !S.bHasStroke) S.bHasFill = true;

    // Bounds in viewBox units, widened by the stroke: pixels beyond them are skipped.
    FBox2D B(ForceInit);
    if (S.Points.Num()) { for (const FVector2D& Pt : S.Points) B += Pt; }
    else { B += S.Center - S.Radii - FVector2D(S.Thickness); B += S.Center + S.Radii + FVector2D(S.Thickness); }
    S.Bounds = B.ExpandBy(S.StrokeWidth * 0.5 + 1e-3);
    return true;
}
}
