// Copyright (c) 2025 EngineWire Contributors
//
// register_gameplay_tags: tags added to the project's own tag list (Config/DefaultGameplayTags.ini), as the Gameplay
// Tags page of Project Settings adds them, and the tag tree rebuilt, so every later call in the session can use them.
// Abilities, effects, cues and smart objects take only registered tags; without this a caller was sent to the ini file.

#include "Domains/GAS/McpGASActionRouting.h"

#include "Foundation/McpCapabilityPrincipal.h"
#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "GameplayTagsManager.h"
#include "GameplayTagsSettings.h"
#include "Misc/Paths.h"

namespace McpGASHandlers
{
namespace
{
TArray<TSharedPtr<FJsonValue>> Strings(const TArray<FString>& Values)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const FString& Value : Values)
	{
		Out.Add(MakeShared<FJsonValueString>(Value));
	}
	return Out;
}
} // namespace

bool HandleGASTagRegistry(const FGASRequestContext& Context, const FString& SubAction)
{
	if (SubAction != TEXT("register_gameplay_tags"))
	{
		return false;
	}
	TArray<FString> Tags;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (Context.Payload->TryGetArrayField(TEXT("tags"), Values))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			Tags.AddUnique(Value.IsValid() ? Value->AsString().TrimStartAndEnd() : FString());
		}
	}
	FString Comment;
	Context.Payload->TryGetStringField(TEXT("comment"), Comment);

	UGameplayTagsManager& Manager = UGameplayTagsManager::Get();
	TArray<FString> Invalid;
	for (const FString& Tag : Tags)
	{
		FText Why;
		FString Fixed;
		if (Tag.IsEmpty() || !Manager.IsValidGameplayTagString(Tag, &Why, &Fixed))
		{
			Invalid.Add(Fixed.IsEmpty() || Fixed == Tag ? FString::Printf(TEXT("'%s' (%s)"), *Tag, *Why.ToString())
			                                            : FString::Printf(TEXT("'%s' (%s; '%s' would do)"), *Tag, *Why.ToString(), *Fixed));
		}
	}
	if (Tags.IsEmpty() || !Invalid.IsEmpty())
	{
		Context.Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId, Tags.IsEmpty()
			? FString(TEXT("tags names no tag to register. Nothing was registered."))
			: FString::Printf(TEXT("Not a valid gameplay tag: %s. Nothing was registered."), *FString::Join(Invalid, TEXT(", "))),
			TEXT("INVALID_ARGUMENT"));
		return true;
	}

	// A new tag rewrites Config/DefaultGameplayTags.ini, which lies under no content path a restricted caller holds.
	if (McpCapabilityPrincipal::ActiveRequestIsPathRestricted() &&
	    Tags.ContainsByPredicate([&Manager](const FString& Tag) { return !Manager.RequestGameplayTag(FName(*Tag), false).IsValid(); }))
	{
		Context.Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId, TEXT("A new tag rewrites the project's "
			"DefaultGameplayTags.ini, which is outside the caller's allowed paths. Nothing was registered."), TEXT("PATH_NOT_PERMITTED"));
		return true;
	}
	UGameplayTagsSettings* Settings = GetMutableDefault<UGameplayTagsSettings>();
	TArray<FString> Added, Already;
	for (const FString& Tag : Tags)
	{
		if (Manager.RequestGameplayTag(FName(*Tag), false).IsValid())
		{
			Already.Add(Tag);
			continue;
		}
		Settings->GameplayTagList.AddUnique(FGameplayTagTableRow(FName(*Tag), Comment));
		Added.Add(Tag);
	}
	bool bSaved = true;
	if (!Added.IsEmpty())
	{
		Settings->GameplayTagList.Sort();
		bSaved = Settings->TryUpdateDefaultConfigFile();
		Manager.EditorRefreshGameplayTagTree();
	}
	TArray<FString> Missing = Added.FilterByPredicate([&Manager](const FString& Tag) { return !Manager.RequestGameplayTag(FName(*Tag), false).IsValid(); });
	if (!Missing.IsEmpty())
	{
		Context.Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId, FString::Printf(TEXT("Added to the "
			"project's tag list but not found after the tag tree was rebuilt: %s."), *FString::Join(Missing, TEXT(", "))), TEXT("REGISTER_FAILED"));
		return true;
	}

	if (!bSaved)
	{
		Context.Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId, FString::Printf(TEXT("%s is registered for this "
			"session but %s could not be written, so it is gone after a restart (is the file read-only?)."), *FString::Join(Added, TEXT(", ")),
			*FPaths::ConvertRelativePathToFull(Settings->GetDefaultConfigFilename())), TEXT("SAVE_FAILED"));
		return true;
	}
	const TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
	Result->SetArrayField(TEXT("registered"), Strings(Added));
	Result->SetArrayField(TEXT("alreadyRegistered"), Strings(Already));
	Result->SetStringField(TEXT("configFile"), FPaths::ConvertRelativePathToFull(Settings->GetDefaultConfigFilename()));
	Result->SetBoolField(TEXT("saved"), bSaved);
	Context.Subsystem->SendAutomationResponse(Context.RequestingSocket, Context.RequestId, true, FString::Printf(TEXT("Registered %d "
		"gameplay tag(s)%s."), Added.Num(), Already.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("; %d were already registered"), Already.Num())), Result);
	return true;
}
} // namespace McpGASHandlers
