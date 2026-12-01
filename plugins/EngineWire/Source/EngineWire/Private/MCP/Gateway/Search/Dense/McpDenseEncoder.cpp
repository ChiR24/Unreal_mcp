// BERT forward pass on the CPU (see the header).

#include "MCP/Gateway/Search/Dense/McpDenseEncoder.h"

#include "Async/ParallelFor.h"
#include "Math/VectorRegister.h"
#include "Misc/FileHelper.h"
#include "Misc/SecureHash.h"

#include <cmath>

namespace
{
// A little-endian reader over the file's bytes.
struct FReader
{
	const TArray<uint8>& Bytes;
	int64 At = 0;
	bool bOk = true;

	bool Take(void* Out, int64 Size)
	{
		if (!bOk || At + Size > Bytes.Num()) { bOk = false; return false; }
		FMemory::Memcpy(Out, Bytes.GetData() + At, Size);
		At += Size;
		return true;
	}
	int32 Int() { int32 V = 0; Take(&V, 4); return V; }
	float Float() { float V = 0.f; Take(&V, 4); return V; }
};

constexpr int32 MaxParallelRows = 64; // output rows a ParallelFor task takes at once

float Lanes(const VectorRegister4Float& V)
{
	alignas(16) float L[4];
	VectorStoreAligned(V, L);
	return (L[0] + L[1]) + (L[2] + L[3]);
}
}

void FMcpDenseEncoder::Row(const FMatrix& M, int32 Index, float* Out)
{
	const int8* Values = M.Values.GetData() + static_cast<int64>(Index) * M.Cols;
	const float Scale = M.Scales[Index];
	for (int32 C = 0; C < M.Cols; ++C) Out[C] = Values[C] * Scale;
}

bool FMcpDenseEncoder::Load(const FString& Path, FString& OutError, FString* OutHash)
{
	// A load that fails leaves no encoder behind, not the shape of an earlier one.
	Hidden = 0;
	Layers.Reset();
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Path))
	{
		OutError = FString::Printf(TEXT("no encoder file at %s"), *Path);
		return false;
	}
	if (OutHash) *OutHash = FMD5::HashBytes(Bytes.GetData(), Bytes.Num());
	FReader R{Bytes};
	char Magic[4] = {};
	R.Take(Magic, 4);
	const int32 Version = R.Int();
	if (!R.bOk || FMemory::Memcmp(Magic, "EWQ8", 4) != 0 || Version != 1)
	{
		OutError = FString::Printf(TEXT("%s is no EWQ8 encoder file of version 1"), *Path);
		return false;
	}
	Vocab = R.Int();
	const int32 Size = R.Int();
	const int32 LayerCount = R.Int();
	Heads = R.Int();
	Inner = R.Int();
	Positions = R.Int();
	const int32 SegmentCount = R.Int();
	R.Int(); // reserved
	Epsilon = R.Float();
	auto Matrix = [&R](FMatrix& M, int32 Rows, int32 Cols)
	{
		M.Rows = R.Int();
		M.Cols = R.Int();
		if (M.Rows != Rows || M.Cols != Cols) { R.bOk = false; return; }
		M.Scales.SetNumUninitialized(Rows);
		M.Values.SetNumUninitialized(static_cast<int64>(Rows) * Cols);
		R.Take(M.Scales.GetData(), Rows * 4ll);
		R.Take(M.Values.GetData(), static_cast<int64>(Rows) * Cols);
	};
	auto Vector = [&R](TArray<float>& V, int32 N)
	{
		if (R.Int() != N) { R.bOk = false; return; }
		V.SetNumUninitialized(N);
		R.Take(V.GetData(), N * 4ll);
	};
	if (!R.bOk || Size <= 0 || Heads <= 0 || Size % Heads != 0 || LayerCount <= 0 || Size % 4 != 0 || Inner <= 0 || Inner % 4 != 0 ||
		Vocab <= 0 || Positions <= 0 || SegmentCount <= 0)
	{
		OutError = TEXT("the encoder file's shape is not a BERT's");
		return false;
	}
	Matrix(Words, Vocab, Size);
	Matrix(PositionTable, Positions, Size);
	Matrix(Segments, SegmentCount, Size);
	Vector(EmbeddingNormGain, Size);
	Vector(EmbeddingNormBias, Size);
	Layers.SetNum(LayerCount);
	for (FLayer& L : Layers)
	{
		Matrix(L.Query, Size, Size); Vector(L.QueryBias, Size);
		Matrix(L.Key, Size, Size); Vector(L.KeyBias, Size);
		Matrix(L.Value, Size, Size); Vector(L.ValueBias, Size);
		Matrix(L.AttentionOut, Size, Size); Vector(L.AttentionOutBias, Size);
		Vector(L.AttentionNormGain, Size); Vector(L.AttentionNormBias, Size);
		Matrix(L.Intermediate, Inner, Size); Vector(L.IntermediateBias, Inner);
		Matrix(L.Output, Size, Inner); Vector(L.OutputBias, Size);
		Vector(L.OutputNormGain, Size); Vector(L.OutputNormBias, Size);
	}
	char End[4] = {};
	R.Take(End, 4);
	if (!R.bOk || FMemory::Memcmp(End, "END8", 4) != 0 || R.At != Bytes.Num())
	{
		OutError = FString::Printf(TEXT("%s is cut short or holds more than one encoder"), *Path);
		Layers.Reset();
		return false;
	}
	Hidden = Size;
	return true;
}

void FMcpDenseEncoder::Linear(const FMatrix& W, const TArray<float>& Bias, const float* In, int32 T, float* Out, const bool bParallel)
{
	const int32 Cols = W.Cols;
	const int32 Rows = W.Rows;
	const int32 Tasks = (Rows + MaxParallelRows - 1) / MaxParallelRows;
	// Each task dequantizes its rows once and takes them against every token: the int8 weights are read once a call.
	ParallelFor(Tasks, [&](int32 Task)
	{
		TArray<float, TInlineAllocator<1536>> Weights;
		Weights.SetNumUninitialized(Cols);
		const int32 First = Task * MaxParallelRows;
		const int32 Last = FMath::Min(Rows, First + MaxParallelRows);
		for (int32 O = First; O < Last; ++O)
		{
			Row(W, O, Weights.GetData());
			const float* Wr = Weights.GetData();
			// Four tokens a pass, each with its own vector accumulator: the weight row is loaded once for the four,
			// and the sums run in SIMD lanes (a float reduction written as one scalar sum does not vectorize).
			int32 Tok = 0;
			for (; Tok + 4 <= T; Tok += 4)
			{
				const float* X0 = In + static_cast<int64>(Tok) * Cols;
				const float* X1 = X0 + Cols;
				const float* X2 = X1 + Cols;
				const float* X3 = X2 + Cols;
				VectorRegister4Float A0 = VectorZeroFloat(), A1 = VectorZeroFloat(), A2 = VectorZeroFloat(), A3 = VectorZeroFloat();
				for (int32 C = 0; C < Cols; C += 4)
				{
					const VectorRegister4Float Wv = VectorLoad(Wr + C);
					A0 = VectorMultiplyAdd(Wv, VectorLoad(X0 + C), A0);
					A1 = VectorMultiplyAdd(Wv, VectorLoad(X1 + C), A1);
					A2 = VectorMultiplyAdd(Wv, VectorLoad(X2 + C), A2);
					A3 = VectorMultiplyAdd(Wv, VectorLoad(X3 + C), A3);
				}
				Out[static_cast<int64>(Tok) * Rows + O] = Lanes(A0) + Bias[O];
				Out[static_cast<int64>(Tok + 1) * Rows + O] = Lanes(A1) + Bias[O];
				Out[static_cast<int64>(Tok + 2) * Rows + O] = Lanes(A2) + Bias[O];
				Out[static_cast<int64>(Tok + 3) * Rows + O] = Lanes(A3) + Bias[O];
			}
			for (; Tok < T; ++Tok)
			{
				const float* X = In + static_cast<int64>(Tok) * Cols;
				VectorRegister4Float A = VectorZeroFloat();
				for (int32 C = 0; C < Cols; C += 4) A = VectorMultiplyAdd(VectorLoad(Wr + C), VectorLoad(X + C), A);
				Out[static_cast<int64>(Tok) * Rows + O] = Lanes(A) + Bias[O];
			}
		}
	}, Tasks < 2 || !bParallel ? EParallelForFlags::ForceSingleThread : EParallelForFlags::None);
}

void FMcpDenseEncoder::Norm(float* Rows, int32 T, const TArray<float>& Gain, const TArray<float>& Bias) const
{
	for (int32 Tok = 0; Tok < T; ++Tok)
	{
		float* X = Rows + static_cast<int64>(Tok) * Hidden;
		double Mean = 0.0;
		for (int32 C = 0; C < Hidden; ++C) Mean += X[C];
		Mean /= Hidden;
		double Var = 0.0;
		for (int32 C = 0; C < Hidden; ++C) Var += (X[C] - Mean) * (X[C] - Mean);
		Var /= Hidden;
		const float Inv = static_cast<float>(1.0 / FMath::Sqrt(Var + Epsilon));
		for (int32 C = 0; C < Hidden; ++C) X[C] = static_cast<float>((X[C] - Mean) * Inv) * Gain[C] + Bias[C];
	}
}

TArray<float> FMcpDenseEncoder::Encode(const TArray<int32>& Ids, const bool bParallel) const
{
	TArray<float> Out = Cls(Ids, nullptr, bParallel);
	double Length = 0.0;
	for (const float Value : Out) Length += static_cast<double>(Value) * Value;
	const float Inv = Length > 0.0 ? static_cast<float>(1.0 / FMath::Sqrt(Length)) : 0.f;
	for (float& Value : Out) Value *= Inv;
	return Out;
}

TArray<float> FMcpDenseEncoder::Cls(const TArray<int32>& Ids, const TArray<int32>* SegmentIds, const bool bParallel) const
{
	TArray<float> Out;
	if (!IsLoaded() || Ids.Num() == 0) return Out;
	const int32 T = FMath::Min(Ids.Num(), Positions);
	const int32 H = Hidden;
	const int32 HeadSize = H / Heads;
	TArray<float> X, Q, K, V, Ctx, Tmp, Wide;
	X.SetNumZeroed(T * H);
	TArray<float> Buffer;
	Buffer.SetNumUninitialized(H);
	for (int32 Tok = 0; Tok < T; ++Tok)
	{
		float* Dst = X.GetData() + Tok * H;
		Row(Words, FMath::Clamp(Ids[Tok], 0, Vocab - 1), Dst);
		Row(PositionTable, Tok, Buffer.GetData());
		for (int32 C = 0; C < H; ++C) Dst[C] += Buffer[C];
		Row(Segments, SegmentIds && SegmentIds->IsValidIndex(Tok) ? FMath::Clamp((*SegmentIds)[Tok], 0, Segments.Rows - 1) : 0, Buffer.GetData());
		for (int32 C = 0; C < H; ++C) Dst[C] += Buffer[C];
	}
	Norm(X.GetData(), T, EmbeddingNormGain, EmbeddingNormBias);
	Q.SetNumUninitialized(T * H); K.SetNumUninitialized(T * H); V.SetNumUninitialized(T * H);
	Ctx.SetNumUninitialized(T * H); Tmp.SetNumUninitialized(T * H); Wide.SetNumUninitialized(T * Inner);
	const float Scale = 1.f / FMath::Sqrt(static_cast<float>(HeadSize));
	TArray<float> Scores;
	Scores.SetNumUninitialized(T);
	for (const FLayer& L : Layers)
	{
		Linear(L.Query, L.QueryBias, X.GetData(), T, Q.GetData(), bParallel);
		Linear(L.Key, L.KeyBias, X.GetData(), T, K.GetData(), bParallel);
		Linear(L.Value, L.ValueBias, X.GetData(), T, V.GetData(), bParallel);
		// One sequence, no padding: every token attends to every token.
		for (int32 Head = 0; Head < Heads; ++Head)
		{
			const int32 Off = Head * HeadSize;
			for (int32 I = 0; I < T; ++I)
			{
				const float* Qi = Q.GetData() + I * H + Off;
				float Top = -FLT_MAX;
				for (int32 J = 0; J < T; ++J)
				{
					const float* Kj = K.GetData() + J * H + Off;
					float Dot = 0.f;
					for (int32 C = 0; C < HeadSize; ++C) Dot += Qi[C] * Kj[C];
					Scores[J] = Dot * Scale;
					Top = FMath::Max(Top, Scores[J]);
				}
				double Sum = 0.0;
				for (int32 J = 0; J < T; ++J) { Scores[J] = FMath::Exp(Scores[J] - Top); Sum += Scores[J]; }
				float* C_ = Ctx.GetData() + I * H + Off;
				for (int32 C = 0; C < HeadSize; ++C) C_[C] = 0.f;
				for (int32 J = 0; J < T; ++J)
				{
					const float P = static_cast<float>(Scores[J] / Sum);
					const float* Vj = V.GetData() + J * H + Off;
					for (int32 C = 0; C < HeadSize; ++C) C_[C] += P * Vj[C];
				}
			}
		}
		Linear(L.AttentionOut, L.AttentionOutBias, Ctx.GetData(), T, Tmp.GetData(), bParallel);
		for (int32 At = 0; At < T * H; ++At) X[At] += Tmp[At];
		Norm(X.GetData(), T, L.AttentionNormGain, L.AttentionNormBias);
		Linear(L.Intermediate, L.IntermediateBias, X.GetData(), T, Wide.GetData(), bParallel);
		for (float& W : Wide) W = 0.5f * W * (1.f + static_cast<float>(std::erf(W * 0.70710678118654752)));
		Linear(L.Output, L.OutputBias, Wide.GetData(), T, Tmp.GetData(), bParallel);
		for (int32 At = 0; At < T * H; ++At) X[At] += Tmp[At];
		Norm(X.GetData(), T, L.OutputNormGain, L.OutputNormBias);
	}
	Out.Append(X.GetData(), H); // [CLS]
	return Out;
}
