#include "MCP/Protocol/McpJsonRpcImageContent.h"
#include "Foundation/BridgeHelpers/Security/McpSecretMask.h"

namespace
{
// A tree deeper than this is not descended: the subtree is preserved verbatim rather than walked to a stack overflow.
constexpr int32 McpMaxImageDepth = McpMaxReplyTreeDepth;

// Whether Text is a picture as an image block carries it: base64, the standard alphabet in groups of four with '=' only
// padding the last. A reply's text copy says a placeholder in its place, and a capability's description quotes such a
// copy in its examples (describe of screenshot or thumbnail_sheet); neither is a picture, and an image block holding one
// is refused whole by the client ("Invalid Base64 string").
bool IsPictureData(const FString& Text)
{
	const int32 Len = Text.Len();
	const int32 Pad = Text.EndsWith(TEXT("==")) ? 2 : Text.EndsWith(TEXT("=")) ? 1 : 0;
	if (Len == 0 || Len % 4 != 0)
	{
		return false;
	}
	for (int32 Index = 0; Index < Len - Pad; ++Index)
	{
		const TCHAR Char = Text[Index];
		const bool bLetter = (Char >= TEXT('A') && Char <= TEXT('Z')) || (Char >= TEXT('a') && Char <= TEXT('z'));
		if (!bLetter && !(Char >= TEXT('0') && Char <= TEXT('9')) && Char != TEXT('+') && Char != TEXT('/'))
		{
			return false;
		}
	}
	return true;
}

/** Deep search for the objects holding imageBase64, each picture once.
 *
 *  A direct tool call puts it at the top level, but a gateway execute wraps the handler
 *  payload in a receipt, so it lands at data/imageBase64 and is mirrored again at
 *  receipt/data/imageBase64. Matching only the top level meant an execute receipt produced
 *  NO image content block at all and shipped the base64 as raw text instead — twice. A reply
 *  of several pictures (a script's screenshots) showed its first alone, the others taken out of its text.
 */
void FindPictures(const TSharedPtr<FJsonObject>& Data, int32 Depth, TArray<TSharedPtr<FJsonObject>>& Out)
{
	if (!Data.IsValid() || Depth > McpMaxImageDepth)
	{
		return;
	}
	FString Probe;
	if (Data->TryGetStringField(TEXT("imageBase64"), Probe) && IsPictureData(Probe) &&
		!Out.ContainsByPredicate([&Probe](const TSharedPtr<FJsonObject>& Had) { return Had->GetStringField(TEXT("imageBase64")).Equals(Probe, ESearchCase::CaseSensitive); }))
	{
		Out.Add(Data);
	}
	for (const auto& Field : Data->Values)
	{
		const bool bList = Field.Value.IsValid() && Field.Value->Type == EJson::Array;
		for (const TSharedPtr<FJsonValue>& Each : bList ? Field.Value->AsArray() : TArray<TSharedPtr<FJsonValue>>{Field.Value})
		{
			const TSharedPtr<FJsonObject>* Nested = nullptr;
			if (Each.IsValid() && Each->TryGetObject(Nested) && Nested)
			{
				FindPictures(*Nested, Depth + 1, Out);
			}
		}
	}
}

/** Copy of Data with every imageBase64 replaced by a placeholder, at any depth. */
TSharedPtr<FJsonObject> StripImagePayload(const TSharedPtr<FJsonObject>& Data, int32 Depth)
{
	if (!Data.IsValid() || Depth > McpMaxImageDepth)
	{
		return Data;
	}
	TSharedPtr<FJsonObject> Stripped = MakeShared<FJsonObject>();
	for (const auto& Field : Data->Values)
	{
		// Bound by value, not by reference: UE 5.8 changed FJsonObject::Values so
		// the key is no longer an FString, and a const FString& cannot bind to
		// the temporary that conversion produces. Copying compiles on both.
		const FString FieldName(Field.Key);
		if (FieldName == TEXT("imageBase64"))
		{
			Stripped->SetStringField(FieldName, TEXT("<omitted; see image content>"));
			continue;
		}
		const TSharedPtr<FJsonObject>* Nested = nullptr;
		if (Field.Value.IsValid() && Field.Value->TryGetObject(Nested) && Nested)
		{
			Stripped->SetObjectField(FieldName, StripImagePayload(*Nested, Depth + 1));
			continue;
		}
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (Field.Value.IsValid() && Field.Value->TryGetArray(Array) && Array)
		{
			TArray<TSharedPtr<FJsonValue>> StrippedArray;
			for (const TSharedPtr<FJsonValue>& Element : *Array)
			{
				const TSharedPtr<FJsonObject>* ElementObject = nullptr;
				if (Element.IsValid() && Element->TryGetObject(ElementObject) && ElementObject)
				{
					StrippedArray.Add(
						MakeShared<FJsonValueObject>(StripImagePayload(*ElementObject, Depth + 1)));
				}
				else
				{
					StrippedArray.Add(Element);
				}
			}
			Stripped->SetArrayField(FieldName, StrippedArray);
			continue;
		}
		Stripped->SetField(FieldName, Field.Value);
	}
	return Stripped;
}
}

namespace McpJsonRpcImage
{
TSharedPtr<FJsonObject> MakeToolTextData(const TSharedPtr<FJsonObject>& Data)
{
	// Untouched when there is no image, so the common path copies nothing.
	TArray<TSharedPtr<FJsonObject>> Pictures;
	FindPictures(Data, 0, Pictures);
	if (Pictures.Num() == 0)
	{
		return Data;
	}
	return StripImagePayload(Data, 0);
}

void AddImageContentIfPresent(const TSharedPtr<FJsonObject>& Data,
	TArray<TSharedPtr<FJsonValue>>& Content)
{
	TArray<TSharedPtr<FJsonObject>> Pictures;
	FindPictures(Data, 0, Pictures);
	for (const TSharedPtr<FJsonObject>& Picture : Pictures)
	{
		FString MimeType;
		Picture->TryGetStringField(TEXT("mimeType"), MimeType);
		TSharedPtr<FJsonObject> ImageContent = MakeShared<FJsonObject>();
		ImageContent->SetStringField(TEXT("type"), TEXT("image"));
		ImageContent->SetStringField(TEXT("data"), Picture->GetStringField(TEXT("imageBase64")));
		ImageContent->SetStringField(TEXT("mimeType"), MimeType.IsEmpty() ? FString(TEXT("image/png")) : MimeType);
		Content.Add(MakeShared<FJsonValueObject>(ImageContent));
	}
}
}
