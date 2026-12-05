// The page size for a reply under options.select / omit (see the header).

#include "MCP/Execute/Request/McpExecuteSelectPage.h"
#include "MCP/Execute/Request/McpExecuteSelect.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Execute/McpNativeReceiptRedaction.h"

namespace McpExecuteSelect
{
int32 PageCharsFor(const TSharedPtr<FJsonObject>& Options, const TSharedPtr<FJsonObject>& Data, int32 PageChars)
{
	if (!Wants(Options) || !Data.IsValid())
	{
		return PageChars;
	}
	TArray<FString> Ignored; // the warnings come once, when the receipt applies select itself
	int64 Whole = 0;
	int64 Selected = 0;
	McpSerializedResultExceeds(Data, 0, &Whole);
	McpSerializedResultExceeds(Apply(Options, Data, Ignored), 0, &Selected);
	if (Selected <= 0 || Whole <= Selected)
	{
		return PageChars;
	}
	const int64 Scaled = static_cast<int64>(PageChars) * Whole / Selected;
	return static_cast<int32>(FMath::Clamp<int64>(Scaled, PageChars, McpReplyCharBudget));
}
} // namespace McpExecuteSelect
