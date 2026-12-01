// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Foundation/Datalog/McpDatalog.h"

class AActor;

// analyze_view's composition rendered from what rule set composition derived (McpPerceptionComposition.cpp measures
// the frame; McpPerceptionCompositionRender.cpp writes the aspects, the notes and the score).
namespace McpPerceptionComposition
{
/** What the proportion check measures of the cells judged: their centre, the nearest power point, the distances to it
 *  and to the frame's centre, the share of the frame they fill, and the saliency's lean left to right and top to bottom. */
struct FProportion
{
    FVector2D Centre = FVector2D::ZeroVector;
    FVector2D Nearest = FVector2D::ZeroVector;
    double Thirds = 0.0, Middle = 0.0, Fill = 0.0, LeanX = 0.0, LeanY = 0.0;
};

/** The composition object: At is the subject's median depth (-1 with no depth drawn, 0 with no subject judged), Median
 *  the median contrast across its outline (-1 with no outline), Harmony Palette's fit when it measured one. */
TSharedPtr<FJsonObject> Render(const McpDatalog::FEngine& Rules, const AActor* Judged, bool bMissing, const FProportion& Shape, float At, float Median,
                               const TSharedPtr<FJsonObject>& Harmony);
} // namespace McpPerceptionComposition
