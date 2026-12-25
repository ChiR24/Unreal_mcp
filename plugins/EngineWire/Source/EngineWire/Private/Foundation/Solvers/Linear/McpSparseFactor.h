// Copyright (c) 2025 EngineWire Contributors
#pragma once

#if MCP_HAS_EIGEN_HEADERS

#include "CoreMinimal.h"

PRAGMA_DEFAULT_VISIBILITY_START
THIRD_PARTY_INCLUDES_START
// Eigen/Sparse also includes SparseCholesky on the very installations that must use LU.
#include <Eigen/SparseCore>
#if MCP_HAS_EIGEN_SPARSE_CHOLESKY
#include <Eigen/SparseCholesky>
#else
#include <Eigen/SparseLU>
#endif
THIRD_PARTY_INCLUDES_END
PRAGMA_DEFAULT_VISIBILITY_END

namespace McpSparse
{
// Both callers store both halves of the matrix and reuse the factorization for many right-hand sides.
#if MCP_HAS_EIGEN_SPARSE_CHOLESKY
using FFactor = Eigen::SimplicialLDLT<Eigen::SparseMatrix<double>>;
#else
using FFactor = Eigen::SparseLU<Eigen::SparseMatrix<double>>;
#endif
} // namespace McpSparse

#endif
