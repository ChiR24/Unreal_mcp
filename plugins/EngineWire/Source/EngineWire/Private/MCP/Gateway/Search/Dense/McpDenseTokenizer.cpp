// BERT uncased WordPiece tokenizer (see the header).

#include "MCP/Gateway/Search/Dense/McpDenseTokenizer.h"

#include "Misc/FileHelper.h"

#if UE_ENABLE_ICU
THIRD_PARTY_INCLUDES_START
#include <unicode/normalizer2.h>
#include <unicode/uchar.h>
#include <unicode/unistr.h>
THIRD_PARTY_INCLUDES_END
#endif

#if UE_ENABLE_ICU
namespace
{
constexpr int32 MaxWordChars = 100;

// The ranges BERT's tokenizer splits into single characters (CJK Unified Ideographs and their extensions).
bool IsCjk(uint32 C)
{
	return (C >= 0x4E00 && C <= 0x9FFF) || (C >= 0x3400 && C <= 0x4DBF) || (C >= 0x20000 && C <= 0x2A6DF) ||
		(C >= 0x2A700 && C <= 0x2B73F) || (C >= 0x2B740 && C <= 0x2B81F) || (C >= 0x2B820 && C <= 0x2CEAF) ||
		(C >= 0xF900 && C <= 0xFAFF) || (C >= 0x2F800 && C <= 0x2FA1F);
}

bool IsWhitespace(uint32 C)
{
	if (C == ' ' || C == '\t' || C == '\n' || C == '\r') return true;
	return u_charType(static_cast<UChar32>(C)) == U_SPACE_SEPARATOR;
}

bool IsControl(uint32 C)
{
	if (C == '\t' || C == '\n' || C == '\r') return false;
	const int8_t Type = u_charType(static_cast<UChar32>(C));
	return Type == U_CONTROL_CHAR || Type == U_FORMAT_CHAR;
}

bool IsPunctuation(uint32 C)
{
	if ((C >= 33 && C <= 47) || (C >= 58 && C <= 64) || (C >= 91 && C <= 96) || (C >= 123 && C <= 126)) return true;
	switch (u_charType(static_cast<UChar32>(C)))
	{
	case U_DASH_PUNCTUATION: case U_START_PUNCTUATION: case U_END_PUNCTUATION: case U_CONNECTOR_PUNCTUATION:
	case U_OTHER_PUNCTUATION: case U_INITIAL_PUNCTUATION: case U_FINAL_PUNCTUATION:
		return true;
	default:
		return false;
	}
}

// Code points of Text (UTF-16 surrogate pairs joined).
TArray<uint32> CodePoints(const FString& Text)
{
	TArray<uint32> Out;
	Out.Reserve(Text.Len());
	for (int32 At = 0; At < Text.Len(); ++At)
	{
		uint32 C = static_cast<uint32>(Text[At]);
		if (C >= 0xD800 && C <= 0xDBFF && At + 1 < Text.Len())
		{
			const uint32 Low = static_cast<uint32>(Text[At + 1]);
			if (Low >= 0xDC00 && Low <= 0xDFFF)
			{
				C = 0x10000 + ((C - 0xD800) << 10) + (Low - 0xDC00);
				++At;
			}
		}
		Out.Add(C);
	}
	return Out;
}

void Append(FString& Out, uint32 C)
{
	if (C >= 0x10000 && sizeof(TCHAR) == 2)
	{
		C -= 0x10000;
		Out.AppendChar(static_cast<TCHAR>(0xD800 + (C >> 10)));
		Out.AppendChar(static_cast<TCHAR>(0xDC00 + (C & 0x3FF)));
	}
	else
	{
		Out.AppendChar(static_cast<TCHAR>(C));
	}
}

// Lower case, then NFD with the combining marks (category Mn) dropped, as BertTokenizer's _run_strip_accents.
FString LowerStripped(const FString& Word)
{
	const TArray<uint32> Points = CodePoints(Word);
	icu::UnicodeString Lower;
	for (const uint32 C : Points) Lower.append(static_cast<UChar32>(u_tolower(static_cast<UChar32>(C))));
	UErrorCode Status = U_ZERO_ERROR;
	const icu::Normalizer2* Nfd = icu::Normalizer2::getNFDInstance(Status);
	icu::UnicodeString Decomposed = U_SUCCESS(Status) && Nfd ? Nfd->normalize(Lower, Status) : Lower;
	if (U_FAILURE(Status)) Decomposed = Lower;
	FString Out;
	for (int32 At = 0; At < Decomposed.length();)
	{
		const UChar32 C = Decomposed.char32At(At);
		At += U16_LENGTH(C);
		if (u_charType(C) != U_NON_SPACING_MARK) Append(Out, static_cast<uint32>(C));
	}
	return Out;
}
} // namespace

bool FMcpDenseTokenizer::Load(const FString& VocabPath, FString& OutError)
{
	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToStringArray(Lines, *VocabPath))
	{
		OutError = FString::Printf(TEXT("no tokenizer vocabulary at %s"), *VocabPath);
		return false;
	}
	Pieces.Reset();
	Ids.Reset();
	for (const FString& Line : Lines)
	{
		Ids.Add(Line, Pieces.Num());
		Pieces.Add(Line);
	}
	const int32* ClsId = Ids.Find(TEXT("[CLS]"));
	const int32* SepId = Ids.Find(TEXT("[SEP]"));
	const int32* UnkId = Ids.Find(TEXT("[UNK]"));
	if (!ClsId || !SepId || !UnkId)
	{
		Pieces.Reset();
		Ids.Reset();
		OutError = FString::Printf(TEXT("the tokenizer vocabulary at %s lacks [CLS], [SEP] or [UNK]"), *VocabPath);
		return false;
	}
	Cls = *ClsId;
	Sep = *SepId;
	Unk = *UnkId;
	return true;
}

TArray<FString> FMcpDenseTokenizer::BasicWords(const FString& Text) const
{
	// Clean and split on whitespace, CJK ideographs standing alone.
	TArray<FString> Spaced;
	FString Current;
	auto Flush = [&]() { if (!Current.IsEmpty()) { Spaced.Add(MoveTemp(Current)); Current.Reset(); } };
	for (const uint32 C : CodePoints(Text))
	{
		if (C == 0 || C == 0xFFFD || IsControl(C)) continue;
		if (IsWhitespace(C)) { Flush(); continue; }
		if (IsCjk(C)) { Flush(); Append(Current, C); Flush(); continue; }
		Append(Current, C);
	}
	Flush();
	// Lower-case and strip accents, then split each on punctuation, a mark its own word.
	TArray<FString> Words;
	for (const FString& Token : Spaced)
	{
		FString Word;
		for (const uint32 C : CodePoints(LowerStripped(Token)))
		{
			if (IsPunctuation(C))
			{
				if (!Word.IsEmpty()) { Words.Add(MoveTemp(Word)); Word.Reset(); }
				FString Mark;
				Append(Mark, C);
				Words.Add(MoveTemp(Mark));
			}
			else
			{
				Append(Word, C);
			}
		}
		if (!Word.IsEmpty()) Words.Add(MoveTemp(Word));
	}
	return Words;
}

void FMcpDenseTokenizer::WordPiece(const FString& Word, TArray<int32>& Out) const
{
	if (CodePoints(Word).Num() > MaxWordChars)
	{
		Out.Add(Unk);
		return;
	}
	TArray<int32> Found;
	for (int32 Start = 0; Start < Word.Len();)
	{
		int32 End = Word.Len();
		int32 Piece = INDEX_NONE;
		while (Start < End)
		{
			const FString Sub = (Start > 0 ? TEXT("##") : TEXT("")) + Word.Mid(Start, End - Start);
			if (const int32* Id = Ids.Find(Sub))
			{
				Piece = *Id;
				break;
			}
			--End;
			// Never end inside a surrogate pair.
			if (End > Start && Word[End] >= 0xDC00 && Word[End] <= 0xDFFF) --End;
		}
		if (Piece == INDEX_NONE)
		{
			Out.Add(Unk); // no pieces spell the word: the whole word is unknown
			return;
		}
		Found.Add(Piece);
		Start = End;
	}
	Out.Append(Found);
}

TArray<int32> FMcpDenseTokenizer::Encode(const FString& Text, int32 MaxTokens) const
{
	TArray<int32> Out;
	if (!IsLoaded()) return Out;
	Out.Add(Cls);
	for (const FString& Word : BasicWords(Text))
	{
		WordPiece(Word, Out);
		// mcp-cap: bound (the encoder's input length)
		if (Out.Num() >= MaxTokens - 1) break;
	}
	// mcp-cap: bound (the encoder's input length)
	if (Out.Num() > MaxTokens - 1) Out.SetNum(MaxTokens - 1);
	Out.Add(Sep);
	return Out;
}
#else
// Without ICU the text cannot be cleaned, folded and split as the encoder was trained (accents, Unicode categories), so
// the encoder is not offered: a near tokenizer would feed it pieces it never saw and rank without saying so.
bool FMcpDenseTokenizer::Load(const FString& VocabPath, FString& OutError)
{
	OutError = TEXT("this build has no ICU, which the encoder's tokenizer needs");
	return false;
}

TArray<int32> FMcpDenseTokenizer::Encode(const FString& Text, int32 MaxTokens) const { return TArray<int32>(); }

TArray<FString> FMcpDenseTokenizer::BasicWords(const FString& Text) const { return TArray<FString>(); }
#endif
