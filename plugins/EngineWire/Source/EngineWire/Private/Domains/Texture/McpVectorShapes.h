#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

// The shapes create_vector_texture draws: each read once from its JSON into an outline or an analytic shape, then
// measured as a signed distance (negative inside) in the viewBox's units.
namespace McpVectorShapes
{

struct FVecShape
{
    FString Type;
    TArray<FVector2D> Points;   // polygon outline or polyline path, in viewBox units
    FVector2D Center = FVector2D::ZeroVector;
    FVector2D Radii = FVector2D::ZeroVector;  // circle/ellipse/ring radii; rect half size
    double Corner = 0.0;        // rect corner radius
    double Thickness = 0.0;     // ring width
    bool bClosed = true;        // polygon (true) or open path (line, polyline)
    bool bHasFill = false;
    FLinearColor Fill = FLinearColor::White;
    bool bHasFillTo = false;
    FLinearColor FillTo = FLinearColor::White;
    double GradientAngle = 90.0; // degrees; 90 runs top to bottom
    bool bHasStroke = false;
    FLinearColor Stroke = FLinearColor::Black;
    double StrokeWidth = 0.0;
    double Opacity = 1.0;
    bool bErase = false;
    FBox2D Bounds = FBox2D(ForceInit);
};

// A colour as {r, g, b, a}, [r, g, b(, a)] in 0-1, "#rrggbb" or "#rrggbbaa"; false for none, "none" or a bad value.
bool ReadColorValue(const TSharedPtr<FJsonValue>& Value, FLinearColor& Out);
// Params' colour Field into InOut, kept when the field is absent or null ("none" reads as transparent); false with
// OutError naming the field when it is given but is none of those shapes (a stray value used to draw the default).
bool ReadColorField(const TSharedPtr<FJsonObject>& Params, const TCHAR* Field, FLinearColor& InOut, FString& OutError);
// Shape Index from its JSON: regular polygons, stars, turned rectangles and turned ellipses become outlines.
bool ParseShape(const TSharedPtr<FJsonObject>& J, int32 Index, FVecShape& S, FString& OutError);
// Signed distance from P to the shape's edge (negative inside); unsigned for an open path.
double ShapeDistance(const FVecShape& S, const FVector2D& P);
}
