#pragma once

#include "CoreMinimal.h"

// A BERT encoder (Devlin et al., NAACL 2019) run on the CPU, for the dense half of search's hybrid retrieval: the
// request and each record become 384-number vectors whose cosine says how near their meanings are, wording aside
// (dense passage retrieval: Karpukhin et al., EMNLP 2020). The model is BAAI's bge-small-en-v1.5 (Xiao et al., C-Pack,
// 2023; MIT licence), 12 layers of 384 with 12 heads, its weights stored int8 per output row with a float scale each
// (Resources/Search/bge-small-en-v1.5/model.ewq8; converting it kept every top-1 of the eval sets as the float model
// had them). The forward pass is the model's own: embeddings plus position plus segment, LayerNorm; per layer
// multi-head self-attention, residual and LayerNorm, a GELU (erf) feed-forward, residual and LayerNorm; the [CLS]
// vector, L2-normalised, is the sentence's.
class FMcpDenseEncoder
{
public:
	/** Reads an EWQ8 file, and its MD5 into OutHash when given (from the bytes read). False, with OutError, when it is
	 *  missing or not one; then no encoder is loaded. */
	bool Load(const FString& Path, FString& OutError, FString* OutHash = nullptr);
	bool IsLoaded() const { return Hidden > 0; }
	int32 Dimensions() const { return Hidden; }
	int32 MaxPositions() const { return Positions; }

	/** The normalised [CLS] vector of Ids (a [CLS] ... [SEP] sequence, at most MaxPositions). Thread-safe: it reads
	 *  the weights only. bParallel spreads each layer's rows and attention heads over the cores (a request, or a few
	 *  pairs side by side); false runs on the calling thread alone (many records encoded side by side). Either way
	 *  the vector is the same to the bit. */
	TArray<float> Encode(const TArray<int32>& Ids, bool bParallel = true) const;
	/** The last layer's [CLS] vector as it is (not normalised), each token of segment SegmentIds[t] (0 when null): a
	 *  pair [CLS] a [SEP] b [SEP] takes 0 over a and 1 over b, as a cross-encoder reads it (McpCrossEncoder.h). */
	TArray<float> Cls(const TArray<int32>& Ids, const TArray<int32>* SegmentIds, bool bParallel = true) const;

private:
	struct FMatrix
	{
		int32 Rows = 0;
		int32 Cols = 0;
		TArray<float> Scales;
		TArray<int8> Values;
	};
	struct FLayer
	{
		FMatrix Query, Key, Value, AttentionOut, Intermediate, Output;
		TArray<float> QueryBias, KeyBias, ValueBias, AttentionOutBias, IntermediateBias, OutputBias;
		TArray<float> AttentionNormGain, AttentionNormBias, OutputNormGain, OutputNormBias;
	};
	int32 Vocab = 0;
	int32 Hidden = 0;
	int32 Heads = 0;
	int32 Inner = 0;
	int32 Positions = 0;
	float Epsilon = 1e-12f;
	FMatrix Words, PositionTable, Segments;
	TArray<float> EmbeddingNormGain, EmbeddingNormBias;
	TArray<FLayer> Layers;

	/** Out[t] = W In[t] + Bias for each of T rows of In (T x W.Cols), Out T x W.Rows; GELU(erf) of it when bGelu
	 *  (McpDenseKernels.cpp, as Attend). */
	static void Linear(const FMatrix& W, const TArray<float>& Bias, const float* In, int32 T, float* Out, bool bParallel, bool bGelu = false);
	/** Multi-head self-attention: Ctx's first Asking rows from those of Q, over all T rows of K and V (each T x
	 *  Hidden); one sequence, no padding, so every token attends to every token. */
	void Attend(const float* Q, const float* K, const float* V, int32 T, int32 Asking, float* Ctx, bool bParallel) const;
	void Norm(float* Rows, int32 T, const TArray<float>& Gain, const TArray<float>& Bias) const;
	static void Row(const FMatrix& M, int32 Index, float* Out);
};
