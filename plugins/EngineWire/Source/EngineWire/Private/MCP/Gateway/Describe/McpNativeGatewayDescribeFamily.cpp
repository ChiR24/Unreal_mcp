// Copyright (c) 2025 EngineWire Contributors
// See McpNativeGatewayDescribeFamily.h.
#include "MCP/Gateway/Describe/McpNativeGatewayDescribeFamily.h"

#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Execute/Request/McpFoldVariantRules.h"
#include "MCP/Gateway/Describe/McpNativeGatewayDescribeMember.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayCatalog.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"
#include "MCP/Gateway/Search/McpSearchSupport.h"
#include "MCP/Protocol/McpJsonRpcReplyCompaction.h"

namespace
{
// What each member does, from the selector's description: one line a member, "value: what it does", its first sentence.
TMap<FString, FString> AboutMembers(const FMcpCapabilityRecord& Record)
{
	TMap<FString, FString> About;
	const TSharedPtr<FJsonObject> Properties = Record.InputSchema.IsValid() ? McpHandlerUtils::GetObjectFieldOrNull(Record.InputSchema, TEXT("properties")) : nullptr;
	const TSharedPtr<FJsonObject> Selector = Properties.IsValid() ? McpHandlerUtils::GetObjectFieldOrNull(Properties, Record.DispatchBySelector) : nullptr;
	FString Description;
	if (!Selector.IsValid() || !Selector->TryGetStringField(TEXT("description"), Description)) return About;
	TArray<FString> Lines;
	Description.ParseIntoArrayLines(Lines);
	for (const FString& Line : Lines)
	{
		FString Value;
		FString Text;
		if (Line.Split(TEXT(": "), &Value, &Text) && Record.DispatchByActions.Contains(Value)) About.Add(Value, McpOneLineSummary(Text));
	}
	return About;
}

// A row a member but Except: the selector's value, what it does, what it requires, the parameters it takes beside those
// every member does, and the describe of it. Each row has its own: one nextCall for all would send a caller that follows
// it as it stands to a member it did not choose.
TArray<TSharedPtr<FJsonValue>> MemberRows(const FMcpCapabilityRecord& Record, const FString& Except)
{
	const TMap<FString, FString> About = AboutMembers(Record);
	const TSharedPtr<FJsonObject> Required = McpVariantRequired(Record);
	TArray<FString> Declared;
	Record.DispatchByDeclaredBy.GetKeys(Declared);
	Declared.Sort([](const FString& L, const FString& R) { return L.Compare(R, ESearchCase::CaseSensitive) < 0; });
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const TPair<FString, FString>& Member : Record.DispatchByActions)
	{
		if (Member.Key.Equals(Except, ESearchCase::CaseSensitive)) continue;
		auto Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("value"), Member.Key);
		if (const FString* Text = About.Find(Member.Key)) Row->SetStringField(TEXT("about"), *Text);
		const TArray<TSharedPtr<FJsonValue>>* Needs = nullptr;
		if (Required.IsValid() && Required->TryGetArrayField(Member.Key, Needs) && Needs) Row->SetArrayField(TEXT("required"), *Needs);
		const TArray<FString> Own = Declared.FilterByPredicate([&](const FString& Name) { return Record.DispatchByDeclaredBy[Name].Contains(Member.Key); });
		if (Own.Num() > 0) Row->SetStringField(TEXT("params"), FString::Join(Own, TEXT(", ")));
		Row->SetObjectField(TEXT("nextCall"), GatewayBuildNextCall(TEXT("describe"), Record.Parent, Member.Value, FString()));
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	return Rows;
}
} // namespace

bool McpIndexLongFamily(const TSharedPtr<FJsonObject>& Contract, const FMcpCapabilityRecord& Record, int32 MaxChars)
{
	if (Record.DispatchBySelector.IsEmpty() || Record.DispatchByActions.Num() < 2) return true;
	int32 Whole = 0, Cut = 0;   // as the caller gets it: the reply leaves out every description the parameter list already holds
	if (!McpSearchSupport::RenderedLength(McpJsonRpcReply::MakeCompactReply(Contract), Whole) || Whole <= MaxChars) return true;
	const FString Public = McpCapabilityPublicAction(Record);
	FString Primary;
	for (const TPair<FString, FString>& Member : Record.DispatchByActions)
	{
		if (Member.Value.Equals(Public, ESearchCase::CaseSensitive)) Primary = Member.Key;
	}
	// The describe that answers everything at once. Without its maxBytes it would answer this index again.
	const TSharedPtr<FJsonObject> Everything = GatewayBuildNextCall(TEXT("describe"), FString(), FString(), FString());
	Everything->SetStringField(TEXT("capability"), Record.Id);
	Everything->SetNumberField(TEXT("maxBytes"), Whole + 1000);
	if (!Primary.IsEmpty())
	{
		McpScopeContractToMember(Contract, Record, Primary);
		if (const TSharedPtr<FJsonObject> Block = McpHandlerUtils::GetObjectFieldOrNull(Contract, TEXT("member")))
		{
			Block->SetArrayField(TEXT("otherMembers"), MemberRows(Record, Primary));   // with what each does: nothing else here says it
			Block->SetObjectField(TEXT("wholeFamily"), Everything);
		}
		return McpSearchSupport::RenderedLength(McpJsonRpcReply::MakeCompactReply(Contract), Cut) && Cut < Whole;
	}
	// What every member takes stays in full; the selector and the rest are each member's to show.
	const TArray<TSharedPtr<FJsonValue>>* Parameters = nullptr;
	TArray<TSharedPtr<FJsonValue>> Shared;
	for (const TSharedPtr<FJsonValue>& Each : Contract->TryGetArrayField(TEXT("parameters"), Parameters) && Parameters ? *Parameters : TArray<TSharedPtr<FJsonValue>>())
	{
		const TSharedPtr<FJsonObject>* View = nullptr;
		FString Name;
		if (Each.IsValid() && Each->TryGetObject(View) && View && (*View)->TryGetStringField(TEXT("name"), Name) &&
			!Name.Equals(Record.DispatchBySelector, ESearchCase::CaseSensitive) && !Record.DispatchByDeclaredBy.Contains(Name)) Shared.Add(Each);
	}
	Contract->SetArrayField(TEXT("parameters"), Shared);
	for (const TCHAR* Field : {TEXT("inputSchema"), TEXT("outputSchema"), TEXT("examples"), TEXT("whenToUse"), TEXT("whenNotToUse"), TEXT("planners"), TEXT("composes"),
		TEXT("cost"), TEXT("behavior"), TEXT("nextCall")})
	{
		Contract->RemoveField(Field);
	}
	Contract->SetStringField(TEXT("scope"), TEXT("family"));
	Contract->SetStringField(TEXT("selector"), Record.DispatchBySelector);
	Contract->SetArrayField(TEXT("members"), MemberRows(Record, FString()));
	Contract->SetObjectField(TEXT("wholeFamily"), Everything);
	Contract->SetStringField(TEXT("message"), FString::Printf(
		TEXT("%d members, each with a contract of its own: pick the one the task needs from members and send that row's nextCall. ")
		TEXT("parameters lists only what every member takes. wholeFamily answers all of it at once, in %d characters."), Record.DispatchByActions.Num(), Whole));
	return McpSearchSupport::RenderedLength(McpJsonRpcReply::MakeCompactReply(Contract), Cut) && Cut < Whole;
}
