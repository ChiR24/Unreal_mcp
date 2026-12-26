#include "Foundation/BridgeHelpers/Security/McpSecretMask.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

namespace
{
// A subtree deeper than the walk goes is MASKED, not returned.
constexpr int32 McpMaxReceiptDepth = McpMaxReplyTreeDepth;

TSharedPtr<FJsonValue> MaskValue(const TSharedPtr<FJsonValue>& Value, int32 Depth);

void MaskSecretsDeepInternal(const TSharedPtr<FJsonObject>& Object, int32 Depth);

// A changed property's old and new value: a write's before, the change journal's from and to, an asset diff's now and
// saved. Values only beside a property's name: an asset or an actor whose own name reads as a credential
// ({name: "SecretDoor", from: "/Game/Old", to: "/Game/New"}) keeps its paths.
bool IsChangedValue(const FJsonObject& Object, const FString& Key)
{
	static const TSet<FString> Keys = {TEXT("before"), TEXT("after"), TEXT("from"), TEXT("to"), TEXT("now"), TEXT("saved")};
	return Keys.Contains(Key.ToLower()) &&
		(Object.HasField(TEXT("property")) || Object.HasField(TEXT("propertyName")) || Object.HasField(TEXT("propertyPath")));
}

TSharedPtr<FJsonValue> MaskValue(const TSharedPtr<FJsonValue>& Value, int32 Depth)
{
	// Every reply comes by here, and JSON has neither: its writer follows an empty pointer, and "inf" is read by no client.
	if (!Value.IsValid() || (Value->Type == EJson::Number && !FMath::IsFinite(Value->AsNumber())))
	{
		return MakeShared<FJsonValueNull>();
	}
	if (Value->Type == EJson::String)
	{
		FString Text;
		McpHandlerUtils::TryGetJsonValueString(Value, Text);
		return MakeShared<FJsonValueString>(McpMaskSecrets(Text));
	}
	if (Value->Type == EJson::Object)
	{
		if (Depth >= McpMaxReceiptDepth)
		{
			return MakeShared<FJsonValueString>(TEXT("[REDACTED]"));
		}
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (!Value->TryGetObject(Object) || !Object || !Object->IsValid())
		{
			return MakeShared<FJsonValueNull>(); // an object value that holds none is followed too
		}
		MaskSecretsDeepInternal(*Object, Depth + 1);
		return Value;
	}
	if (Value->Type == EJson::Array)
	{
		if (Depth >= McpMaxReceiptDepth)
		{
			return MakeShared<FJsonValueString>(TEXT("[REDACTED]"));
		}
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (Value->TryGetArray(Array) && Array)
		{
			TArray<TSharedPtr<FJsonValue>> Masked;
			for (const TSharedPtr<FJsonValue>& Element : *Array)
			{
				Masked.Add(MaskValue(Element, Depth + 1));
			}
			return MakeShared<FJsonValueArray>(Masked);
		}
	}
	return Value;
}

void MaskSecretsDeepInternal(const TSharedPtr<FJsonObject>& Object, int32 Depth)
{
	if (!Object.IsValid())
	{
		return;
	}
	// A reflection reply names the property it read in one field and carries the
	// value in a generic sibling: `{propertyName:"CapabilityToken", value:"<token>"}`.
	// Key-name classification is blind to that — the key holding the secret is
	// `value`, which names nothing — so the NAME-BEARING sibling is consulted once
	// per object and, when it names a credential, the generic carriers are masked
	// alongside the secret-named keys.
	const bool bSiblingNamesCredential = McpNamesCredentialBySibling(Object);
	for (auto& Pair : Object->Values)
	{
		// A secret-named KEY masks its ENTIRE value whatever the value's shape:
		// an object, an array and a number can each carry a credential just as
		// well as a string, and recursing would only find leaves that no longer
		// carry the keyword context the string masker needs. A boolean cannot:
		// `bSecret: true` is a flag.
		const FString Key(*Pair.Key);
		const bool bGenericSiblingCarrier =
			bSiblingNamesCredential && (McpIsGenericValueKey(Key) || IsChangedValue(*Object, Key));
		// No boolean carries a credential. The sibling path spares numbers too; a
		// secret-NAMED key still masks a number, since a PIN or code is one.
		const bool bBoolean = Pair.Value.IsValid() && Pair.Value->Type == EJson::Boolean;
		const bool bMasked = !bBoolean && (McpIsSecretKey(Key)
			|| (bGenericSiblingCarrier && Pair.Value.IsValid() && Pair.Value->Type != EJson::Number));
		if (bMasked)
		{
			Pair.Value = MakeShared<FJsonValueString>(TEXT("[REDACTED]"));
			continue;
		}
		Pair.Value = MaskValue(Pair.Value, Depth);
	}
}
}  // namespace

void McpMaskSecretsDeep(const TSharedPtr<FJsonObject>& Object)
{
	MaskSecretsDeepInternal(Object, 0);
}

bool McpHoldsMasked(const TSharedPtr<FJsonValue>& Value, int32 Depth)
{
	const EJson Type = Value.IsValid() && Depth < McpMaxReplyTreeDepth ? Value->Type : EJson::Null;
	if (Type == EJson::Array)
	{
		return Value->AsArray().ContainsByPredicate([Depth](const TSharedPtr<FJsonValue>& Each) { return McpHoldsMasked(Each, Depth + 1); });
	}
	if (Type == EJson::Object)
	{
		for (const auto& Pair : Value->AsObject()->Values)
		{
			if (McpHoldsMasked(Pair.Value, Depth + 1))
			{
				return true;
			}
		}
	}
	return Type == EJson::String && Value->AsString() == TEXT("[REDACTED]");
}

int32 McpMaskedPageLength(const FString& Masked, int32 Offset, int32 MaxChars)
{
	static const FString Marker(TEXT("[REDACTED]"));
	int32 Count = FMath::Clamp(Masked.Len() - Offset, 0, FMath::Max(MaxChars, 1));
	FString Page = Masked.Mid(Offset, Count);
	for (FString Again = McpMaskSecrets(Page); Again != Page; Again = McpMaskSecrets(Page))
	{
		int32 Same = 0;
		while (Same < Page.Len() && Same < Again.Len() && Page[Same] == Again[Same])
		{
			++Same;
		}
		// All of the page is the start of what the second pass gives: its last value is a cut "[REDACTED]", masked whole
		// again. The page ends before that value.
		if (Same == Page.Len() && Again.EndsWith(Marker, ESearchCase::CaseSensitive))
		{
			Same = Again.Len() - Marker.Len();
		}
		if (Same <= 0 || Same >= Count)
		{
			break;
		}
		Count = Same;
		Page.LeftInline(Count);
	}
	return Count;
}
