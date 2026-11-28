// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

PRAGMA_DEFAULT_VISIBILITY_START
THIRD_PARTY_INCLUDES_START
#include <Eigen/Dense>
THIRD_PARTY_INCLUDES_END
PRAGMA_DEFAULT_VISIBILITY_END

namespace McpModalFem
{
/** The cube element's stiffness, 24 x 24 (corner a = x + 2y + 4z, three components each), side Size: trilinear shape
 *  functions plus Wilson's nine incompatible modes (1 - xi^2 per direction per component), condensed out. */
Eigen::MatrixXd CubeStiffness(double Size, double Young, double Poisson);
} // namespace McpModalFem
