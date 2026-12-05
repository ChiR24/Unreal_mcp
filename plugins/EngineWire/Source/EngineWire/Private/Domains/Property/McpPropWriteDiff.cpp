// A write's diff (see the header).

#include "Domains/Property/McpPropWriteDiff.h"

#include "Domains/Property/McpPropTarget.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/Reflection/McpPropertyReflection.h"

namespace McpPropertyDiff
{
namespace
{
// The key's property on Object, as a write resolves it (a setter key reads the flag its setter keeps); null for none,
// or for an instanced object, which exports under a new name every time and so never compares.
FProperty* Resolve(UObject* Object, const FString& Key, void*& OutContainer)
{
	FString Resolved, Error;
	FProperty* Property = Object ? McpPropertyTarget::ResolveForWrite(Object, Key, OutContainer, Resolved, Error) : nullptr;
	return Property && OutContainer && !Property->HasAnyPropertyFlags(CPF_InstancedReference | CPF_ContainsInstancedReference)
		? Property : nullptr;
}
}

void AddWriteDiff(FJsonObject& Reply, const TSharedPtr<FJsonValue>& Before, bool bChanged)
{
	if (!bChanged) Reply.SetBoolField(TEXT("unchanged"), true);
	else if (Before.IsValid()) Reply.SetField(TEXT("before"), Before);
}

FSnapshot Take(UObject* Object, const TArray<FString>& Keys)
{
	FSnapshot Out;
	for (const FString& Key : Keys)
	{
		void* Container = nullptr;
		FProperty* Property = Resolve(Object, Key, Container);
		Out.Keys.Add(Key);
		Out.Texts.Add(Property ? McpPropertyTarget::ValueText(Property, Container) : FString());
		Out.Values.Add(Property ? McpPropertyReflection::ExportWrittenValueToJson(Container, Property) : nullptr);
	}
	return Out;
}

TArray<TSharedPtr<FJsonValue>> Rows(UObject* Object, const FSnapshot& Before, const TArray<FString>& Applied)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (int32 At = 0; At < Before.Keys.Num(); ++At)
	{
		const FString& Key = Before.Keys[At];
		const bool bApplied = Applied.ContainsByPredicate([&Key](const FString& Name) { return Name.Equals(Key, ESearchCase::IgnoreCase); });
		TSharedPtr<FJsonObject> Row = McpHandlerUtils::CreateResultObject();
		Row->SetStringField(TEXT("propertyName"), Key);
		Row->SetBoolField(TEXT("applied"), bApplied);
		void* Container = nullptr;
		FProperty* Property = Resolve(Object, Key, Container);
		if (Property)
		{
			Row->SetField(TEXT("value"), McpPropertyReflection::ExportWrittenValueToJson(Container, Property));
			if (bApplied && Before.Values[At].IsValid())
			{
				AddWriteDiff(*Row, Before.Values[At], McpPropertyTarget::ValueText(Property, Container) != Before.Texts[At]);
			}
		}
		Out.Add(MakeShared<FJsonValueObject>(Row));
	}
	return Out;
}
}
