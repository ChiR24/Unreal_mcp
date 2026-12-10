#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"

// Where an HTTP/1.1 answer ends (RFC 9112 6), so that only a whole answer is handed on.
namespace
{
using McpRemoteHttp::EFraming;

constexpr int32 MaxAnswerHeadBytes = 16384;
constexpr int32 MaxChunkLineBytes = 1024;

struct FAnswerHead
{
	int32 Status = 0;
	bool bHttp10 = false;
	TArray<TPair<FString, FString>> Fields;
	int32 End = 0;   // the offset just past the empty line
};

int32 FindCrlfFrom(TArrayView<const uint8> Raw, int32 From)
{
	for (int32 At = From; At + 1 < Raw.Num(); ++At)
	{
		if (Raw[At] == '\r' && Raw[At + 1] == '\n')
		{
			return At;
		}
	}
	return INDEX_NONE;
}

FString TextOfBytes(TArrayView<const uint8> Raw, int32 From, int32 To)
{
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Raw.GetData() + From), To - From);
	return FString(Text.Length(), Text.Get());
}

bool IsAsciiDigit(TCHAR Ch)
{
	return Ch >= TEXT('0') && Ch <= TEXT('9');
}

EFraming RefuseFraming(FString& OutError, const FString& Why)
{
	OutError = Why;
	return EFraming::Invalid;
}

int32 HexDigitOf(uint8 Byte)
{
	return (Byte >= '0' && Byte <= '9') ? Byte - '0' : (Byte >= 'a' && Byte <= 'f') ? Byte - 'a' + 10
		: (Byte >= 'A' && Byte <= 'F') ? Byte - 'A' + 10 : -1;
}

// A Content-Length value: 1*DIGIT that fits an int32, else -1.
int64 DecimalLength(const FString& Text)
{
	int64 Value = Text.IsEmpty() ? -1 : 0;
	for (int32 Index = 0; Index < Text.Len() && Value >= 0; ++Index)
	{
		Value = IsAsciiDigit(Text[Index]) && Index < 10 ? Value * 10 + (Text[Index] - TEXT('0')) : -1;
	}
	return Value <= MAX_int32 ? Value : -1;
}

// One answer's head at From: the status line, then field lines up to an empty line.
EFraming ReadAnswerHead(TArrayView<const uint8> Raw, int32 From, FAnswerHead& Out, FString& OutError)
{
	TArray<FString> Lines;
	for (int32 At = From;;)
	{
		const int32 LineEnd = FindCrlfFrom(Raw, At);
		if (LineEnd == INDEX_NONE || LineEnd - From > MaxAnswerHeadBytes)
		{
			const bool bTooLong = (LineEnd == INDEX_NONE ? Raw.Num() : LineEnd) - From > MaxAnswerHeadBytes;
			return bTooLong ? RefuseFraming(OutError, TEXT("its head is too long")) : EFraming::NeedMore;
		}
		if (LineEnd == At && Lines.Num() > 0)
		{
			Out.End = LineEnd + 2;
			break;
		}
		Lines.Add(TextOfBytes(Raw, At, LineEnd));
		At = LineEnd + 2;
	}
	// HTTP/1.x, then a status code of 100 to 599.
	const FString& Status = Lines[0];
	if (Status.Len() < 12 || !Status.StartsWith(TEXT("HTTP/1."), ESearchCase::CaseSensitive) || !IsAsciiDigit(Status[7])
		|| Status[8] != TEXT(' ') || Status[9] < TEXT('1') || Status[9] > TEXT('5') || !IsAsciiDigit(Status[10])
		|| !IsAsciiDigit(Status[11]) || (Status.Len() > 12 && Status[12] != TEXT(' ')))
	{
		return RefuseFraming(OutError, TEXT("it is not an HTTP/1.x answer"));
	}
	Out.Status = (Status[9] - TEXT('0')) * 100 + (Status[10] - TEXT('0')) * 10 + (Status[11] - TEXT('0'));
	Out.bHttp10 = Status[7] == TEXT('0');
	Out.Fields.Reset();
	for (int32 Index = 1; Index < Lines.Num(); ++Index)
	{
		const FString& Line = Lines[Index];
		int32 Colon = INDEX_NONE;
		if (Line[0] == TEXT(' ') || Line[0] == TEXT('\t'))
		{
			// A folded line continues the field above (RFC 9112 5.2); one before any field is passed over (2.2).
			if (Out.Fields.Num() > 0)
			{
				Out.Fields.Last().Value = Out.Fields.Last().Value + TEXT(" ") + Line.TrimStartAndEnd();
			}
			continue;
		}
		if (!Line.FindChar(TEXT(':'), Colon) || Line.Left(Colon).TrimEnd().IsEmpty())
		{
			return RefuseFraming(OutError, TEXT("a header line is malformed"));
		}
		Out.Fields.Emplace(Line.Left(Colon).TrimEnd(), Line.Mid(Colon + 1).TrimStartAndEnd());
	}
	return EFraming::Complete;
}

// A chunked body at At (RFC 9112 7.1): each chunk's size line and its closing CRLF are checked before the chunk is
// taken; extensions and trailer fields are read past.
EFraming Dechunk(TArrayView<const uint8> Raw, int32 At, TArray<uint8>& OutBody, FString& OutError)
{
	for (;;)
	{
		const int32 LineEnd = FindCrlfFrom(Raw, At);
		if (LineEnd == INDEX_NONE)
		{
			return Raw.Num() - At > MaxChunkLineBytes ? RefuseFraming(OutError, TEXT("a chunk size line is too long")) : EFraming::NeedMore;
		}
		int64 Size = 0;
		int32 Cursor = At;
		for (; Cursor < LineEnd && HexDigitOf(Raw[Cursor]) >= 0 && Size <= MAX_int32; ++Cursor)
		{
			Size = Size * 16 + HexDigitOf(Raw[Cursor]);
		}
		const int32 Digits = Cursor - At;
		while (Cursor < LineEnd && (Raw[Cursor] == ' ' || Raw[Cursor] == '\t'))
		{
			++Cursor;
		}
		if (Digits == 0 || Size > MAX_int32 || (Cursor < LineEnd && Raw[Cursor] != ';'))
		{
			return RefuseFraming(OutError, TEXT("a chunk size line is malformed"));
		}
		At = LineEnd + 2;
		if (Size == 0)
		{
			// The trailer section: field lines up to an empty line.
			for (int32 End = FindCrlfFrom(Raw, At); End != INDEX_NONE; End = FindCrlfFrom(Raw, At))
			{
				if (End == At)
				{
					return EFraming::Complete;
				}
				At = End + 2;
			}
			return EFraming::NeedMore;
		}
		if (Raw.Num() - At < Size + 2)
		{
			return EFraming::NeedMore;
		}
		const int32 DataEnd = At + static_cast<int32>(Size);
		if (Raw[DataEnd] != '\r' || Raw[DataEnd + 1] != '\n')
		{
			return RefuseFraming(OutError, TEXT("a chunk does not end where its size says"));
		}
		OutBody.Append(Raw.GetData() + At, static_cast<int32>(Size));
		At = DataEnd + 2;
	}
}

// The body's framing from the final answer's fields, and the body when it is whole.
EFraming FrameBody(TArrayView<const uint8> Raw, const FAnswerHead& Head, bool bClosedCleanly, TArray<uint8>& OutBody, FString& OutError)
{
	if (Head.Status < 200 || Head.Status == 204 || Head.Status == 304)
	{
		return EFraming::Complete;
	}
	TArray<FString> Codings;
	bool bCoded = false;
	int64 Length = -1;
	for (const TPair<FString, FString>& Field : Head.Fields)
	{
		TArray<FString> Items;
		if (Field.Key.Equals(TEXT("Transfer-Encoding"), ESearchCase::IgnoreCase))
		{
			bCoded = true;
			Field.Value.ParseIntoArray(Items, TEXT(","), true);
			for (const FString& Item : Items)
			{
				const FString Coding = Item.TrimStartAndEnd();
				if (!Coding.IsEmpty())
				{
					Codings.Add(Coding);
				}
			}
		}
		else if (Field.Key.Equals(TEXT("Content-Length"), ESearchCase::IgnoreCase))
		{
			// Repeats of one value are that value (RFC 9110 8.6); anything else is refused.
			Field.Value.ParseIntoArray(Items, TEXT(","), false);
			bool bValid = Items.Num() > 0;
			for (const FString& Item : Items)
			{
				const int64 Value = DecimalLength(Item.TrimStartAndEnd());
				bValid = bValid && Value >= 0 && (Length < 0 || Value == Length);
				Length = Value;
			}
			if (!bValid)
			{
				return RefuseFraming(OutError, TEXT("its Content-Length is not one valid number"));
			}
		}
	}
	if (bCoded)
	{
		// Transfer-Encoding wins over Content-Length; only chunked alone is decoded, and HTTP/1.0 has no codings.
		if (Head.bHttp10 || Codings.Num() != 1 || !Codings[0].Equals(TEXT("chunked"), ESearchCase::IgnoreCase))
		{
			return RefuseFraming(OutError, FString::Printf(TEXT("its transfer coding '%s' is not chunked alone"),
				*FString::Join(Codings, TEXT(", ")).Left(64)));
		}
		return Dechunk(Raw, Head.End, OutBody, OutError);
	}
	const int32 Available = Raw.Num() - Head.End;
	if (Length >= 0)
	{
		if (Available < Length)
		{
			return EFraming::NeedMore;
		}
		OutBody.Append(Raw.GetData() + Head.End, static_cast<int32>(Length));
		return EFraming::Complete;
	}
	// Framed by the connection's end: whole only when the server closed it cleanly (RFC 9112 9.8).
	if (!bClosedCleanly)
	{
		return EFraming::NeedMore;
	}
	OutBody.Append(Raw.GetData() + Head.End, Available);
	return EFraming::Complete;
}
}

namespace McpRemoteHttp
{
EFraming FrameAnswer(TArrayView<const uint8> Raw, bool bClosedCleanly, FAnswer& Out, FString& OutError)
{
	FAnswerHead Head;
	int32 From = 0;
	EFraming HeadFraming = ReadAnswerHead(Raw, From, Head, OutError);
	// An interim 1xx answer has no body; the final answer follows it (RFC 9110 15.2).
	while (HeadFraming == EFraming::Complete && Head.Status < 200 && Head.Status != 101)
	{
		From = Head.End;
		HeadFraming = ReadAnswerHead(Raw, From, Head, OutError);
	}
	if (HeadFraming != EFraming::Complete)
	{
		return HeadFraming;
	}
	FAnswer Answer;
	Answer.Status = Head.Status;
	Answer.Head = TextOfBytes(Raw, From, Head.End - 4);
	const EFraming Framing = FrameBody(Raw, Head, bClosedCleanly, Answer.Body, OutError);
	if (Framing == EFraming::Complete)
	{
		Out = MoveTemp(Answer);
	}
	return Framing;
}
}
