// Copyright (c) 2025 EngineWire Contributors
// A small dense symmetric positive definite system solved by Cholesky factorisation (the slab fit's damped normal
// equations, McpLookDevFit.cpp).
#pragma once

#include "CoreMinimal.h"
#include "Containers/StaticArray.h"

namespace McpLookDev {
// Solves A x = b for a symmetric positive definite A by Cholesky; false if A is not positive definite.
template <int32 Params>
bool CholeskySolve(TStaticArray<double, Params * Params> A, TStaticArray<double, Params> B, TStaticArray<double, Params> &X) {
  for (int32 J = 0; J < Params; ++J) {
    double D = A[J * Params + J];
    for (int32 K = 0; K < J; ++K) {
      D -= A[J * Params + K] * A[J * Params + K];
    }
    if (D <= 0) {
      return false;
    }
    D = FMath::Sqrt(D);
    A[J * Params + J] = D;
    for (int32 I = J + 1; I < Params; ++I) {
      double V = A[I * Params + J];
      for (int32 K = 0; K < J; ++K) {
        V -= A[I * Params + K] * A[J * Params + K];
      }
      A[I * Params + J] = V / D;
    }
  }
  for (int32 I = 0; I < Params; ++I) { // forward
    for (int32 K = 0; K < I; ++K) {
      B[I] -= A[I * Params + K] * B[K];
    }
    B[I] /= A[I * Params + I];
  }
  for (int32 I = Params - 1; I >= 0; --I) { // back
    for (int32 K = I + 1; K < Params; ++K) {
      B[I] -= A[K * Params + I] * B[K];
    }
    B[I] /= A[I * Params + I];
  }
  X = B;
  return true;
}
} // namespace McpLookDev
