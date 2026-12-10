// The encoder's two hot loops, matrix rows and attention (see McpDenseEncoder.h). Each output is summed in one fixed
// order whichever thread makes it and whatever it is made beside, so a vector is the same to the bit at any core count.

#include "MCP/Gateway/Search/Dense/McpDenseEncoder.h"

#include "Async/ParallelFor.h"
#include "Math/VectorRegister.h"

#include <cmath>

namespace
{
// Output rows a ParallelFor task takes at once: a layer of 384 rows makes 12 tasks, so four cores end it together.
constexpr int32 MaxParallelRows = 32;

float Lanes(const VectorRegister4Float& V)
{
	alignas(16) float L[4];
	VectorStoreAligned(V, L);
	return (L[0] + L[1]) + (L[2] + L[3]);
}

float Gelu(const float W)
{
	return 0.5f * W * (1.f + static_cast<float>(std::erf(W * 0.70710678118654752)));
}
}

void FMcpDenseEncoder::Linear(const FMatrix& W, const TArray<float>& Bias, const float* In, int32 T, float* Out, const bool bParallel,
	const bool bGelu)
{
	const int32 Cols = W.Cols;
	const int32 Rows = W.Rows;
	const int32 Tasks = (Rows + MaxParallelRows - 1) / MaxParallelRows;
	auto Made = [&Bias, bGelu](const VectorRegister4Float& Sum, int32 O) { const float Y = Lanes(Sum) + Bias[O]; return bGelu ? Gelu(Y) : Y; };
	// Each task dequantizes its rows once and takes them against every token: the int8 weights are read once a call.
	ParallelFor(Tasks, [&](int32 Task)
	{
		TArray<float, TInlineAllocator<3072>> Weights;
		Weights.SetNumUninitialized(2 * Cols);
		const int32 First = Task * MaxParallelRows;
		const int32 Last = FMath::Min(Rows, First + MaxParallelRows);
		for (int32 O = First; O < Last; O += 2)
		{
			// Two rows a pass (an odd last row goes twice) against four tokens, each output with its own vector
			// accumulator: a token's numbers are loaded once for both rows, the sums run in SIMD lanes (a float reduction
			// written as one scalar sum does not vectorize), and each takes the columns in order as a row alone would.
			const int32 O2 = FMath::Min(O + 1, Last - 1);
			Row(W, O, Weights.GetData());
			Row(W, O2, Weights.GetData() + Cols);
			const float* Wa = Weights.GetData();
			const float* Wb = Wa + Cols;
			int32 Tok = 0;
			for (; Tok + 4 <= T; Tok += 4)
			{
				const float* X = In + static_cast<int64>(Tok) * Cols;
				VectorRegister4Float A[4], B[4];
				for (int32 K = 0; K < 4; ++K) A[K] = B[K] = VectorZeroFloat();
				for (int32 C = 0; C < Cols; C += 4)
				{
					const VectorRegister4Float Va = VectorLoad(Wa + C);
					const VectorRegister4Float Vb = VectorLoad(Wb + C);
					for (int32 K = 0; K < 4; ++K)
					{
						const VectorRegister4Float Xv = VectorLoad(X + K * Cols + C);
						A[K] = VectorMultiplyAdd(Va, Xv, A[K]);
						B[K] = VectorMultiplyAdd(Vb, Xv, B[K]);
					}
				}
				for (int32 K = 0; K < 4; ++K)
				{
					Out[static_cast<int64>(Tok + K) * Rows + O] = Made(A[K], O);
					Out[static_cast<int64>(Tok + K) * Rows + O2] = Made(B[K], O2);
				}
			}
			for (; Tok < T; ++Tok)
			{
				const float* X = In + static_cast<int64>(Tok) * Cols;
				VectorRegister4Float A = VectorZeroFloat(), B = VectorZeroFloat();
				for (int32 C = 0; C < Cols; C += 4)
				{
					const VectorRegister4Float Xv = VectorLoad(X + C);
					A = VectorMultiplyAdd(VectorLoad(Wa + C), Xv, A);
					B = VectorMultiplyAdd(VectorLoad(Wb + C), Xv, B);
				}
				Out[static_cast<int64>(Tok) * Rows + O] = Made(A, O);
				Out[static_cast<int64>(Tok) * Rows + O2] = Made(B, O2);
			}
		}
	}, Tasks < 2 || !bParallel ? EParallelForFlags::ForceSingleThread : EParallelForFlags::None);
}

void FMcpDenseEncoder::Attend(const float* Q, const float* K, const float* V, const int32 T, const int32 Asking, float* Ctx,
	const bool bParallel) const
{
	const int32 H = Hidden;
	const int32 HeadSize = H / Heads;
	const int32 Padded = (T + 3) / 4 * 4;
	const VectorRegister4Float Scale = VectorSetFloat1(1.f / FMath::Sqrt(static_cast<float>(HeadSize)));
	ParallelFor(Heads, [&](int32 Head)
	{
		const int32 Off = Head * HeadSize;
		// The head's keys column by column (HeadSize x Padded, zero past T), so a query meets four keys a pass: each
		// lane adds its own key's products one column after another, in the order a sum over the columns takes them.
		TArray<float> Keys;
		Keys.SetNumZeroed(HeadSize * Padded);
		for (int32 J = 0; J < T; ++J)
		{
			for (int32 C = 0; C < HeadSize; ++C) Keys[C * Padded + J] = K[static_cast<int64>(J) * H + Off + C];
		}
		TArray<float> Scores;
		Scores.SetNumUninitialized(Padded);
		for (int32 I = 0; I < Asking; ++I)
		{
			const float* Qi = Q + static_cast<int64>(I) * H + Off;
			for (int32 J = 0; J < Padded; J += 4)
			{
				VectorRegister4Float Dot = VectorZeroFloat();
				for (int32 C = 0; C < HeadSize; ++C)
				{
					Dot = VectorAdd(Dot, VectorMultiply(VectorLoadFloat1(Qi + C), VectorLoad(Keys.GetData() + C * Padded + J)));
				}
				VectorStore(VectorMultiply(Dot, Scale), Scores.GetData() + J);
			}
			float Top = -FLT_MAX;
			for (int32 J = 0; J < T; ++J) Top = FMath::Max(Top, Scores[J]);
			double Sum = 0.0;
			for (int32 J = 0; J < T; ++J) { Scores[J] = FMath::Exp(Scores[J] - Top); Sum += Scores[J]; }
			float* Out = Ctx + static_cast<int64>(I) * H + Off;
			for (int32 C = 0; C < HeadSize; ++C) Out[C] = 0.f;
			for (int32 J = 0; J < T; ++J)
			{
				const float P = static_cast<float>(Scores[J] / Sum);
				const float* Vj = V + static_cast<int64>(J) * H + Off;
				for (int32 C = 0; C < HeadSize; ++C) Out[C] += P * Vj[C];
			}
		}
	}, bParallel ? EParallelForFlags::None : EParallelForFlags::ForceSingleThread);
}
