#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"

// The shape every describe listing shares (McpNativeGatewayDescribeOverview.cpp, Describe/McpNativeGatewayDescribeIntent.cpp).
namespace McpDescribeListing
{
// Rows [Offset, Offset + Limit) of a listing, and whether more follow.
template <typename T>
TArray<T> ListingPage(const TArray<T>& Entries, int32 Offset, int32 Limit, bool& bOutHasMore)
{
	TArray<T> Rows;
	for (int32 Index = Offset; Index < Entries.Num() && Rows.Num() < Limit; ++Index) Rows.Add(Entries[Index]);
	bOutHasMore = Offset + Rows.Num() < Entries.Num();
	return Rows;
}

// The rows and the paging fields every listing carries: <rows>, <prefix>Count, Offset, Limit and HasMore.
inline void SetListing(const TSharedPtr<FJsonObject>& Out, const TCHAR* Rows, const TCHAR* Prefix,
	const TArray<TSharedPtr<FJsonValue>>& Page, int32 Count, int32 Offset, int32 Limit, bool bHasMore)
{
	Out->SetArrayField(Rows, Page);
	Out->SetNumberField(FString(Prefix) + TEXT("Count"), Count);
	Out->SetNumberField(FString(Prefix) + TEXT("Offset"), Offset);
	Out->SetNumberField(FString(Prefix) + TEXT("Limit"), Limit);
	Out->SetBoolField(FString(Prefix) + TEXT("HasMore"), bHasMore);
}

inline TSharedPtr<FJsonObject> BrowseCall(const FString& Domain, const FString& Family)
{
	TSharedPtr<FJsonObject> Next = GatewayBuildNextCall(TEXT("describe"), FString(), FString(), FString());
	if (!Domain.IsEmpty()) Next->SetStringField(TEXT("domain"), Domain);
	if (!Family.IsEmpty()) Next->SetStringField(TEXT("family"), Family);
	return Next;
}

inline TSharedPtr<FJsonObject> BrowseEnvelope(const TCHAR* Scope, const FMcpCapabilityStore& Store)
{
	auto Out = MakeShared<FJsonObject>();
	Out->SetBoolField(TEXT("success"), true);
	Out->SetStringField(TEXT("operation"), TEXT("describe"));
	Out->SetStringField(TEXT("catalogRevision"), Store.GetCatalogRevision());
	Out->SetStringField(TEXT("scope"), Scope);
	return Out;
}
} // namespace McpDescribeListing
