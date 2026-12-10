// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/WidgetAuthoring/Audit/McpWidgetAudit.h"

namespace McpDatalog { struct FFactSet; }

// What audit_widget measures in C++ before rule set widget judges it (McpWidgetAudit.h): here each text's contrast.
namespace McpWidgetAudit
{
/** A text's contrast as measured: its colour and the colour behind it, and their WCAG ratio; bHalo when the colour
 *  behind it is its outline. */
struct FContrast
{
    double Ratio = 0.0;
    FColor Fore = FColor::Black;
    FColor Back = FColor::Black;
    bool bHalo = false;
};

/** Measures each text of Items against Pixels (McpWidgetAuditContrast.cpp): facts contrast(i, ratio, font, bold), and
 *  the colours by item for the detail; with Layers, covered(i) for a text block none of whose glyphs show. Nothing
 *  when Pixels is not a Size picture. */
void ReadContrast(const TArray<FItem>& Items, const TArray<FColor>& Pixels, const WidgetAuthoringHelpers::FMcpTextLayers* Layers, FIntPoint Size,
                  McpDatalog::FFactSet& Facts, TMap<int32, FContrast>& Out);

/** #RRGGBB. */
FString Hex(const FColor& Color);
} // namespace McpWidgetAudit
