// Copyright (c) 2025 EngineWire Contributors
// describe with param "inputs, judge, watch": each as a describe of it alone answers, in one reply that says what they share once.
// A session new to sample_motion asked for a dozen of its parameters one after the other.
#include "MCP/Gateway/McpNativeGatewayDescribe.h"

#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

TSharedPtr<FJsonObject> McpDescribeSeveralParameters(const FMcpDiscoveryQuery& Input, const FMcpCapabilityStore& Store,
	FMcpToolEnabledPredicate IsToolEnabled)
{
	TArray<FString> Names;
	Input.Param.ParseIntoArray(Names, TEXT(","));
	const int32 Asked = Names.Num();
	Names.SetNum(FMath::Clamp(Asked, 1, 32)); // commas alone name one that is not there, and are told those there are
	TSharedPtr<FJsonObject> Out, Refused;
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const FString& Name : Names)
	{
		FMcpDiscoveryQuery One = Input;
		One.Param = Name.TrimStartAndEnd();
		const TSharedPtr<FJsonObject> Told = McpGatewayDescribeCapability(One, Store, IsToolEnabled);
		bool bTold = false;
		if (!Told->TryGetBoolField(TEXT("success"), bTold) || !bTold)
		{
			// One that is not there is told in its place; the names there are, only when none of them is.
			Refused = Told;
			const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("param"), One.Param);
			Row->SetStringField(TEXT("error"), Told->GetStringField(TEXT("error")));
			Row->SetArrayField(TEXT("suggestions"), McpHandlerUtils::ToJsonStringArray(McpHandlerUtils::GetStringArrayField(Told, TEXT("suggestions"))));
			if (const TSharedPtr<FJsonValue> Near = Told->TryGetField(TEXT("nearest"))) Row->SetField(TEXT("nearest"), Near);
			Rows.Add(MakeShared<FJsonValueObject>(Row));
			continue;
		}
		const TSharedPtr<FJsonObject>* Grant = nullptr;
		const bool bGrant = Told->TryGetObjectField(TEXT("consentGrant"), Grant) && Grant;
		if (!Out.IsValid())
		{
			Out = MakeShared<FJsonObject>();
		}
		if (bGrant && (!Out->HasField(TEXT("consentGrant")) || (*Grant)->GetStringField(TEXT("acknowledge")) == TEXT("elevated")))
		{
			Out->SetObjectField(TEXT("consentGrant"), *Grant); // the strictest covers a call that sends them all
		}
		Told->RemoveField(TEXT("consentGrant"));
		for (const TCHAR* Shared : {TEXT("action"), TEXT("capability"), TEXT("catalogRevision"), TEXT("message"), TEXT("migratedFrom"), TEXT("operation"), TEXT("parentTool"), TEXT("scope"), TEXT("success")})
		{
			if (const TSharedPtr<FJsonValue> Value = Told->TryGetField(Shared))
			{
				Out->SetField(Shared, Value);
				Told->RemoveField(Shared);
			}
		}
		Rows.Add(MakeShared<FJsonValueObject>(Told));
	}
	if (!Out.IsValid())
	{
		return Refused;
	}
	Out->SetStringField(TEXT("message"), Asked > Names.Num()
		? FString::Printf(TEXT("The first %d of the %d parameters asked for: ask for the others in another describe."), Names.Num(), Asked)
		: FString(TEXT("The schema of each parameter asked for. Pass them with the exact casing shown.")));
	Out->SetArrayField(TEXT("parameters"), Rows);
	Out->SetStringField(TEXT("scope"), TEXT("parameters"));
	return Out;
}
