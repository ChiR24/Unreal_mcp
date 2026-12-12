// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

namespace McpCharMath
{
// Jacobi eigen-decomposition of a symmetric 3x3 matrix: eigenvalues in D, eigenvectors as the columns of V.
inline void Jacobi3(double A[3][3], double D[3], double V[3][3])
{
	for (int32 I = 0; I < 3; ++I)
	{
		for (int32 J = 0; J < 3; ++J) V[I][J] = I == J ? 1.0 : 0.0;
	}
	for (int32 Sweep = 0; Sweep < 50; ++Sweep)
	{
		const double Off = FMath::Abs(A[0][1]) + FMath::Abs(A[0][2]) + FMath::Abs(A[1][2]);
		if (Off < 1e-15) break;
		for (int32 P = 0; P < 2; ++P)
		{
			for (int32 Q = P + 1; Q < 3; ++Q)
			{
				if (FMath::Abs(A[P][Q]) < 1e-300) continue;
				const double Theta = (A[Q][Q] - A[P][P]) / (2.0 * A[P][Q]);
				const double T = (Theta >= 0 ? 1.0 : -1.0) / (FMath::Abs(Theta) + FMath::Sqrt(Theta * Theta + 1.0));
				const double C = 1.0 / FMath::Sqrt(T * T + 1.0), S = T * C;
				for (int32 K = 0; K < 3; ++K)
				{
					const double Akp = A[K][P], Akq = A[K][Q];
					A[K][P] = C * Akp - S * Akq;
					A[K][Q] = S * Akp + C * Akq;
				}
				for (int32 K = 0; K < 3; ++K)
				{
					const double Apk = A[P][K], Aqk = A[Q][K];
					A[P][K] = C * Apk - S * Aqk;
					A[Q][K] = S * Apk + C * Aqk;
				}
				for (int32 K = 0; K < 3; ++K)
				{
					const double Vkp = V[K][P], Vkq = V[K][Q];
					V[K][P] = C * Vkp - S * Vkq;
					V[K][Q] = S * Vkp + C * Vkq;
				}
			}
		}
	}
	for (int32 I = 0; I < 3; ++I) D[I] = A[I][I];
}
} // namespace McpCharMath
