// McpNativeGatewayOutputProjection.cpp — projects a handler result onto the
// capability output contract: declared properties, with undeclared handler
// fields folded into a declared `details` boundary object.

#include "MCP/Execute/McpNativeGatewayValidation.h"
#include "MCP/Execute/McpNativeGatewaySchemaValidation.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace
{
// One name for one thing in every reply. A declared property's "x-aliases" lists the older names handlers
// still answer the same value under (blueprintPath for the asset a call made, nodeGuid for a node id), matched from the
// live replies of every suite. The canonical name is filled from the first alias present; the old name is handled as
// before: a declared one (marked "deprecated") keeps answering, an undeclared one is folded into details.
const TArray<TSharedPtr<FJsonValue>>* McpAliasesOf(const TSharedPtr<FJsonObject>& Schema)
{
	const TArray<TSharedPtr<FJsonValue>>* Aliases = nullptr;
	return Schema.IsValid() && Schema->TryGetArrayField(TEXT("x-aliases"), Aliases) ? Aliases : nullptr;
}

TSharedPtr<FJsonValue> McpFindByAlias(const TArray<TSharedPtr<FJsonValue>>& Aliases, std::initializer_list<const FJsonObject*> Sources)
{
	for (const TSharedPtr<FJsonValue>& Alias : Aliases)
	{
		for (const FJsonObject* Source : Sources)
		{
			const TSharedPtr<FJsonValue> Found = Source && Alias.IsValid() ? Source->TryGetField(Alias->AsString()) : nullptr;
			if (Found.IsValid() && Found->Type != EJson::Null)
			{
				return Found;
			}
		}
	}
	return nullptr;
}

TSharedPtr<FJsonObject> McpSchemaOf(const TSharedPtr<FJsonValue>& Value)
{
	const TSharedPtr<FJsonObject>* Object = nullptr;
	return Value.IsValid() && Value->TryGetObject(Object) && Object ? *Object : nullptr;
}

// The value with canonical names filled in wherever its schema declares them, nested objects and list items included.
// Copies only what changes: the handler's own objects are shared, never edited.
TSharedPtr<FJsonValue> McpCanonicalNames(const TSharedPtr<FJsonValue>& Value, const TSharedPtr<FJsonObject>& Schema)
{
	if (!Value.IsValid() || !Schema.IsValid())
	{
		return Value;
	}
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (Value->TryGetArray(List))
	{
		const TSharedPtr<FJsonObject> Items = McpSchemaOf(Schema->TryGetField(TEXT("items")));
		if (!Items.IsValid())
		{
			return Value;
		}
		TArray<TSharedPtr<FJsonValue>> Out;
		bool bChanged = false;
		for (const TSharedPtr<FJsonValue>& Item : *List)
		{
			Out.Add(McpCanonicalNames(Item, Items));
			bChanged = bChanged || Out.Last() != Item;
		}
		return bChanged ? MakeShared<FJsonValueArray>(Out) : Value;
	}
	const TSharedPtr<FJsonObject>* Object = nullptr;
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	if (!Value->TryGetObject(Object) || !Object || !Schema->TryGetObjectField(TEXT("properties"), Properties) || !Properties)
	{
		return Value;
	}
	TSharedPtr<FJsonObject> Copy;
	for (const auto& Property : (*Properties)->Values)
	{
		const TSharedPtr<FJsonObject> PropertySchema = McpSchemaOf(Property.Value);
		const TSharedPtr<FJsonValue>* Field = (*Object)->Values.Find(Property.Key);
		TSharedPtr<FJsonValue> Named;
		if (Field)
		{
			Named = McpCanonicalNames(*Field, PropertySchema);
			if (Named == *Field) continue;
		}
		else if (const TArray<TSharedPtr<FJsonValue>>* Aliases = McpAliasesOf(PropertySchema))
		{
			Named = McpCanonicalNames(McpFindByAlias(*Aliases, {Object->Get()}), PropertySchema);
		}
		if (!Named.IsValid()) continue;
		if (!Copy.IsValid())
		{
			Copy = MakeShared<FJsonObject>();
			Copy->Values = (*Object)->Values;
		}
		Copy->Values.Add(Property.Key, Named);
	}
	return Copy.IsValid() ? MakeShared<FJsonValueObject>(Copy) : Value;
}
} // namespace

TSharedPtr<FJsonObject> McpProjectCanonicalOutput(
	const TSharedPtr<FJsonObject>& Result, const TSharedPtr<FJsonObject>& OutputSchema)
{
	if (!Result.IsValid())
	{
		return Result;
	}
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	if (!OutputSchema.IsValid() ||
		!OutputSchema->TryGetObjectField(TEXT("properties"), Properties) || !Properties)
	{
		return MakeShared<FJsonObject>();
	}
	const TSharedPtr<FJsonObject>* Payload = nullptr;
	// A declared data field is a value, not a second source of fields (e.g. a JSON file with its own success or path).
	const bool bHasPayload = !(*Properties)->HasField(TEXT("data")) && Result->TryGetObjectField(TEXT("data"), Payload) && Payload;
	TSharedPtr<FJsonObject> Projected = MakeShared<FJsonObject>();
	for (const auto& Property : (*Properties)->Values)
	{
		const TSharedPtr<FJsonObject> PropertySchema = McpSchemaOf(Property.Value);
		if (const TSharedPtr<FJsonValue>* Field = Result->Values.Find(Property.Key))
		{
			Projected->Values.Add(Property.Key, McpCanonicalNames(*Field, PropertySchema));
		}
		else if (const TSharedPtr<FJsonValue>* PayloadField = bHasPayload ? (*Payload)->Values.Find(Property.Key) : nullptr)
		{
			Projected->Values.Add(Property.Key, McpCanonicalNames(*PayloadField, PropertySchema));
		}
		else if (const TArray<TSharedPtr<FJsonValue>>* Aliases = McpAliasesOf(PropertySchema))
		{
			if (TSharedPtr<FJsonValue> Found = McpFindByAlias(*Aliases, {Result.Get(), bHasPayload ? Payload->Get() : nullptr}))
			{
				Projected->Values.Add(Property.Key, McpCanonicalNames(Found, PropertySchema));
			}
		}
	}
	// Handlers publish rich payloads at the top level while many records declare
	// only {success, details}. Fold every undeclared handler field into the
	// declared `details` reflection-boundary object so the data survives a
	// closed contract (struct/enum/datatable reads used to return bare success).
	if ((*Properties)->HasField(TEXT("details")))
	{
		TSharedPtr<FJsonObject> Details;
		if (const TSharedPtr<FJsonValue>* Existing = Projected->Values.Find(TEXT("details")))
		{
			const TSharedPtr<FJsonObject>* ExistingObject = nullptr;
			if ((*Existing)->TryGetObject(ExistingObject) && ExistingObject)
			{
				Details = MakeShared<FJsonObject>(); // a copy: what the handler answered is not added to
				Details->Values = (*ExistingObject)->Values;
			}
		}
		// The receipt carries the message, the expectations, the Play test they became and the changed packages (in changes)
		// at its top: folded here
		// as well, a reply printed them twice.
		// requestId, liveRevisions and type "automation_response" are the bridge frame's own fields. Any other type is the
		// handler's (set_struct_member_type answers the member's new type in it) and is kept.
		auto Fold = [&Properties, &Details](const TSharedPtr<FJsonObject>& Source)
		{
			for (const auto& Entry : Source->Values)
			{
				const bool bFrameField = Entry.Key == TEXT("requestId") || Entry.Key == TEXT("liveRevisions") ||
					(Entry.Key == TEXT("type") && Entry.Value.IsValid() && Entry.Value->Type == EJson::String && Entry.Value->AsString() == TEXT("automation_response"));
				if (Entry.Key == TEXT("data") || bFrameField || Entry.Key == TEXT("message") || Entry.Key == TEXT("expectations") || Entry.Key == TEXT("playTest") ||
					Entry.Key == TEXT("changedPackages") || (*Properties)->HasField(Entry.Key))
				{
					continue;
				}
				if (!Details.IsValid())
				{
					Details = MakeShared<FJsonObject>();
				}
				if (!Details->HasField(Entry.Key))
				{
					Details->Values.Add(Entry.Key, Entry.Value);
				}
			}
		};
		Fold(Result);
		if (bHasPayload)
		{
			Fold(*Payload);
		}
		if (Details.IsValid())
		{
			// A details object whose schema declares names (a list the handler answers under an undeclared field) gets them too.
			Projected->Values.Add(TEXT("details"),
				McpCanonicalNames(MakeShared<FJsonValueObject>(Details), McpSchemaOf((*Properties)->TryGetField(TEXT("details")))));
		}
	}
	return Projected;
}

TSharedPtr<FJsonObject> McpLiftReplyPayload(const TSharedPtr<FJsonObject>& Result, const TSharedPtr<FJsonObject>& OutputSchema)
{
	if (McpSchemaDeclaresProperty(OutputSchema, TEXT("data")))
	{
		return Result; // the contract owns this field, including any object inside it
	}
	const TSharedPtr<FJsonObject>* Payload = nullptr;
	if (!Result.IsValid() || !Result->TryGetObjectField(TEXT("data"), Payload) || !Payload)
	{
		return Result;
	}
	TSharedPtr<FJsonObject> Lifted = MakeShared<FJsonObject>();
	Lifted->Values = Result->Values;
	Lifted->RemoveField(TEXT("data"));
	for (const auto& Entry : (*Payload)->Values)
	{
		if (!Lifted->Values.Contains(Entry.Key))
		{
			Lifted->Values.Add(Entry.Key, Entry.Value);
		}
	}
	return Lifted;
}
