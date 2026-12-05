#pragma once

#include "CoreMinimal.h"

// BERT's uncased WordPiece tokenizer (Devlin et al., NAACL 2019; Wu et al. 2016), as the encoder of McpDenseEncoder.h
// was trained with it (Hugging Face BertTokenizer, do_lower_case): text cleaned (NUL, U+FFFD and control characters
// dropped, whitespace made a space), CJK ideographs split apart, lower-cased, accents stripped (NFD, combining marks
// dropped), split on whitespace and punctuation (every ASCII non-alphanumeric, and Unicode category P), then each word
// cut greedily into the longest pieces the vocabulary holds, a continuation written ##piece; a word of more than 100
// characters, or one no pieces spell, is [UNK]. Ids are framed [CLS] ... [SEP] and cut to MaxTokens.
class FMcpDenseTokenizer
{
	// Pieces compare by case: FString keys otherwise ignore it.
	struct FPieceKeyFuncs : BaseKeyFuncs<TPair<FString, int32>, FString, false>
	{
		static const FString& GetSetKey(const TPair<FString, int32>& Element) { return Element.Key; }
		static bool Matches(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); }
		static uint32 GetKeyHash(const FString& Key) { return FCrc::StrCrc32(*Key); }
	};

public:
	/** Loads vocab.txt (one piece per line, its line number its id). False, with OutError, when the file is missing or
	 *  lacks the special pieces, or the build has no ICU (the cleaning and accent folding need it). */
	bool Load(const FString& VocabPath, FString& OutError);
	bool IsLoaded() const { return Pieces.Num() > 0; }

	/** Text's ids, framed by [CLS] and [SEP], at most MaxTokens of them. */
	TArray<int32> Encode(const FString& Text, int32 MaxTokens) const;
	/** The words BERT's basic tokenizer makes of Text (cleaned, lower-cased, accents stripped, split): for the tests. */
	TArray<FString> BasicWords(const FString& Text) const;

	int32 VocabSize() const { return Pieces.Num(); }

private:
	TMap<FString, int32, FDefaultSetAllocator, FPieceKeyFuncs> Ids;
	TArray<FString> Pieces;
	int32 Cls = INDEX_NONE;
	int32 Sep = INDEX_NONE;
	int32 Unk = INDEX_NONE;
	void WordPiece(const FString& Word, TArray<int32>& Out) const;
};
