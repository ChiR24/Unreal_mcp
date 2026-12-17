// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS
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

/** The rigid motions of the body on these grid nodes (three translations, three rotations about the nodes' centre),
 *  in the mass-weighted coordinates (Root: the square root of each degree of freedom's lumped mass), orthonormal:
 *  3 x Nodes rows, one column a motion. */
Eigen::MatrixXd RigidBasis(const TArray<FIntVector>& Nodes, const Eigen::VectorXd& Root);
} // namespace McpModalFem

#endif
