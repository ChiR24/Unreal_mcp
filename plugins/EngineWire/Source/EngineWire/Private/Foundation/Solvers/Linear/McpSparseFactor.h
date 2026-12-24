// Copyright (c) 2025 EngineWire Contributors
#pragma once

#if MCP_HAS_EIGEN_HEADERS

#include "CoreMinimal.h"

PRAGMA_DEFAULT_VISIBILITY_START
THIRD_PARTY_INCLUDES_START
#include <Eigen/Sparse>
#if EIGEN_VERSION_AT_LEAST(3, 4, 0)
#include <Eigen/SparseCholesky>
#endif
THIRD_PARTY_INCLUDES_END
PRAGMA_DEFAULT_VISIBILITY_END

namespace McpSparse
{
/** One factorization of a symmetric positive definite matrix (both halves stored), solved for many right-hand sides:
 *  Eigen's sparse Cholesky. UE 5.0 carries Eigen 3.3, whose Cholesky is LGPL and does not compile in the MPL2-only mode
 *  the engine sets for Eigen; its sparse LU does, and solves the same systems as exactly and about as fast. */
#if EIGEN_VERSION_AT_LEAST(3, 4, 0)
using FFactor = Eigen::SimplicialLDLT<Eigen::SparseMatrix<double>>;
#else
using FFactor = Eigen::SparseLU<Eigen::SparseMatrix<double>>;
#endif
} // namespace McpSparse

#endif
