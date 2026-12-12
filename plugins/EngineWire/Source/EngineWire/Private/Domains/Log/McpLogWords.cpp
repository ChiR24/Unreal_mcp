#include "Domains/Log/McpLogWords.h"

#include "Dom/JsonValue.h"
#include "UObject/NameTypes.h"

namespace McpLogWords
{
namespace Kept // named: a unity blob merges files, and anonymous helper names collide
{
constexpr int32 MaxRequests = 256;
constexpr int32 MaxKeptWords = 4 * MaxSuppliedWords; // all kept requests' words: the oldest requests go first

// What each held caller's request supplied, oldest first, how many words those hold, and the one being served (game
// thread only).
TMap<FString, TSharedRef<const TSet<FName>>> ByRequest;
TArray<FString> Order;
int32 KeptWords = 0;
const TSet<FName>* Active = nullptr;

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

void Forget(const FString& RequestId)
{
	if (const TSharedRef<const TSet<FName>>* Found = ByRequest.Find(RequestId))
	{
		KeptWords -= (*Found)->Num();
		ByRequest.Remove(RequestId);
	}
	Order.Remove(RequestId);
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
	Kept::Forget(RequestId);
	while (Kept::Order.Num() > 0 && (Kept::Order.Num() >= Kept::MaxRequests || Kept::KeptWords + Words->Num() > Kept::MaxKeptWords))
	{
		const FString Oldest = Kept::Order[0]; // a copy: Forget removes it from Order, which may not hand it its own element
		Kept::Forget(Oldest);
	}
	Kept::Order.Add(RequestId);
	Kept::ByRequest.Add(RequestId, Words);
	Kept::KeptWords += Words->Num();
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
	// A script's step ("<id>#step3") runs on what its script supplied.
	const int32 Step = RequestId.Find(TEXT("#step"), ESearchCase::CaseSensitive);
	if (const TSharedRef<const TSet<FName>>* Found = Kept::ByRequest.Find(Step == INDEX_NONE ? RequestId : RequestId.Left(Step)))
	{
		Words = *Found;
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
