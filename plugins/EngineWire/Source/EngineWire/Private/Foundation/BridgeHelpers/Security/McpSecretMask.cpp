#include "Foundation/BridgeHelpers/Security/McpSecretMask.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

namespace
{
// A subtree deeper than the walk goes is MASKED, not returned.
constexpr int32 McpMaxReceiptDepth = McpMaxReplyTreeDepth;

TSharedPtr<FJsonValue> MaskValue(const TSharedPtr<FJsonValue>& Value, int32 Depth);

void MaskSecretsDeepInternal(const TSharedPtr<FJsonObject>& Object, int32 Depth);

TSharedPtr<FJsonValue> MaskValue(const TSharedPtr<FJsonValue>& Value, int32 Depth)
{
	if (!Value.IsValid())
	{
		return Value;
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
		if (Value->TryGetObject(Object) && Object)
		{
			MaskSecretsDeepInternal(*Object, Depth + 1);
		}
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
			bSiblingNamesCredential && McpIsGenericValueKey(Key);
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
