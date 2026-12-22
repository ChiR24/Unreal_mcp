// Copyright (c) 2025 EngineWire Contributors
//
// The plugin's mesh and reports (McpSpatialCore.h) to and from the core's own types, for the files that call the core.
// They may throw (an allocation that fails): called inside the try of the function that needs them.

#pragma once

#include "CoreMinimal.h"
#include "McpSpatialCore.h"

#include "ManifoldOps.h"

namespace McpSpatial::Convert
{
/** In as the core reads it, its positions and normals taken through Placement when one is given. */
ewspatial::AttributedMesh ToCore(const FMesh& In, const FTransform* Placement = nullptr);

FMesh FromCore(const ewspatial::AttributedMesh& In);
FTopology FromCore(const ewspatial::TopologyReport& R);
FResult FromCore(const ewspatial::ManifoldResult& R);
} // namespace McpSpatial::Convert
