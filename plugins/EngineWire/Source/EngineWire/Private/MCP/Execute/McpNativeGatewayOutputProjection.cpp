// McpNativeGatewayOutputProjection.cpp — projects a handler result onto the
// capability output contract: declared properties, with undeclared handler
// fields folded into a declared `details` boundary object.

#include "MCP/Execute/McpNativeGatewayValidation.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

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
	const bool bHasPayload = Result->TryGetObjectField(TEXT("data"), Payload) && Payload;
	TSharedPtr<FJsonObject> Projected = MakeShared<FJsonObject>();
	for (const auto& Property : (*Properties)->Values)
	{
		if (const TSharedPtr<FJsonValue>* Field = Result->Values.Find(Property.Key))
		{
			Projected->Values.Add(Property.Key, *Field);
		}
		else if (bHasPayload)
		{
			if (const TSharedPtr<FJsonValue>* PayloadField = (*Payload)->Values.Find(Property.Key))
			{
				Projected->Values.Add(Property.Key, *PayloadField);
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
				Details = *ExistingObject;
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
			Projected->SetObjectField(TEXT("details"), Details);
		}
	}
	return Projected;
}

TSharedPtr<FJsonObject> McpLiftReplyPayload(const TSharedPtr<FJsonObject>& Result)
{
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
