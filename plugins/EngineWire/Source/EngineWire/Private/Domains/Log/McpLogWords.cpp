#include "Domains/Log/McpLogWords.h"

#include "Core/Security/McpPrequeueGate.h"
#include "Dom/JsonValue.h"
#include "UObject/NameTypes.h"

namespace McpLogWords
{
namespace Kept // named: a unity blob merges files, and anonymous helper names collide
{
// What a held caller's request supplied, and which request under its id it was (McpPrequeueGate::RequestSerial).
struct FRequestWords
{
	uint64 Serial = 0;
	TSharedRef<const TSet<FName>> Words;
};

// What each held caller's open request supplied, and the one being served (game thread only). A request is kept for as
// long as the gate keeps its caller, which is until its reply (a latent one included); the gate keeps no more than
// MaxRemembered requests open and refuses a new one past that, never dropping an open one, so what is kept here is at
// most that many requests of MaxSuppliedWords each.
TMap<FString, FRequestWords> ByRequest;
const TSet<FName>* Active = nullptr;

// Whether the request kept under RequestId with Serial is still open: the gate holds its caller, and no later request
// has taken its id.
bool IsOpen(const FString& RequestId, uint64 Serial)
{
	return Serial != 0 && McpPrequeueGate::RequestSerial(RequestId) == Serial;
}

// Drops the words of every request that has ended (its reply went, or it was refused or dropped), so the words of one
// still running are never pushed out by newer calls.
void ForgetEnded()
{
	for (auto It = ByRequest.CreateIterator(); It; ++It)
	{
		if (!IsOpen(It.Key(), It.Value().Serial))
		{
			It.RemoveCurrent();
		}
	}
}

bool IsBreak(TCHAR Char)
{
	return FChar::IsWhitespace(Char) || FCString::Strchr(INVALID_OBJECTNAME_CHARACTERS, Char) != nullptr;
}

// False once the payload supplies more than one call may (MaxSuppliedWords names, MaxSuppliedDepth levels): it is then
// refused whole, so no name it supplies is judged as if another had written it.
bool AddWords(const FString& Text, TSet<FName>& Words)
{
	ForEachName(Text, [&Words](FName Word) { if (Words.Num() <= MaxSuppliedWords) Words.Add(Word); });
	return Words.Num() <= MaxSuppliedWords;
}

bool AddWords(const TSharedPtr<FJsonValue>& Value, TSet<FName>& Words, int32 Depth)
{
	if (!Value.IsValid())
	{
		return true;
	}
	if (Depth > MaxSuppliedDepth)
	{
		return false;
	}
	if (Value->Type == EJson::String)
	{
		return AddWords(Value->AsString(), Words);
	}
	if (Value->Type == EJson::Array)
	{
		for (const TSharedPtr<FJsonValue>& Each : Value->AsArray())
		{
			if (!AddWords(Each, Words, Depth + 1)) return false;
		}
	}
	else if (Value->Type == EJson::Object && Value->AsObject().IsValid())
	{
		for (const auto& Field : Value->AsObject()->Values)
		{
			if (!AddWords(FString(*Field.Key), Words) || !AddWords(Field.Value, Words, Depth + 1)) return false;
		}
	}
	return true;
}

} // namespace Kept

void ForEachName(const FString& Text, TFunctionRef<void(FName)> Each)
{
	const TCHAR* Chars = *Text;
	const auto Emit = [&Each, Chars](int32 Start, int32 End)
	{
		const int32 Length = End - Start;
		const FName Word = Length >= 2 && Length < NAME_SIZE ? FName(Length, Chars + Start, FNAME_Find) : FName();
		if (!Word.IsNone())
		{
			Each(Word);
		}
	};
	for (int32 Index = 0; Index < Text.Len();)
	{
		if (Kept::IsBreak(Chars[Index]))
		{
			++Index;
			continue;
		}
		const int32 Start = Index;
		bool bMixed = false;
		for (; Index < Text.Len() && !Kept::IsBreak(Chars[Index]); ++Index)
		{
			bMixed |= !FChar::IsIdentifier(Chars[Index]);
		}
		Emit(Start, Index);
		for (int32 Run = Start; bMixed && Run < Index; ++Run)
		{
			const int32 From = Run;
			while (Run < Index && FChar::IsIdentifier(Chars[Run]))
			{
				++Run;
			}
			if (Run > From)
			{
				Emit(From, Run);
			}
		}
	}
}

bool Remember(const FString& RequestId, const TSharedPtr<FJsonObject>& Payload)
{
	if (RequestId.IsEmpty() || !Payload.IsValid())
	{
		return true;
	}
	TSharedRef<TSet<FName>> Words = MakeShared<TSet<FName>>();
	if (!Kept::AddWords(MakeShared<FJsonValueObject>(Payload), *Words, 0))
	{
		return false;
	}
	Kept::ForgetEnded();
	// Kept while the gate keeps its caller: a call it holds no caller for is no client's, and has no words to keep.
	if (const uint64 Serial = McpPrequeueGate::RequestSerial(RequestId))
	{
		Kept::ByRequest.Add(RequestId, Kept::FRequestWords{Serial, Words});
	}
	return true;
}

FString Refusal()
{
	return FString::Printf(TEXT("This call supplies more names than one call of a caller held to paths may (%d distinct, nested "
		"at most %d deep). Nothing was done."), MaxSuppliedWords, MaxSuppliedDepth);
}

FScope::FScope(const FString& RequestId)
	: Previous(Kept::Active)
{
	// A script's step ("<id>#step3") runs on what its script supplied, when the server linked it to that request while it
	// is open (McpPrequeueGate::IsStepRequest), never because of how its id reads.
	const int32 Step = RequestId.Find(TEXT("#step"), ESearchCase::CaseSensitive);
	const FString Parent = Step == INDEX_NONE ? FString() : RequestId.Left(Step);
	const FString& Request = !Parent.IsEmpty() && McpPrequeueGate::IsStepRequest(RequestId, Parent) ? Parent : RequestId;
	const Kept::FRequestWords* Found = Kept::ByRequest.Find(Request);
	if (Found && Kept::IsOpen(Request, Found->Serial))
	{
		Words = Found->Words;
	}
	Kept::Active = Words.Get();
}

FScope::~FScope()
{
	Kept::Active = Previous;
}

bool Supplied(FName Word)
{
	return IsInGameThread() && Kept::Active && Kept::Active->Contains(Word);
}
} // namespace McpLogWords
