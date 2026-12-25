#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class FMcpNativeTransport;

/**
 * Status bar widget showing MCP server state.
 * Displays: ● MCP :3000 (2), and ", remote on" while remote access is.
 */
class SMcpStatusBarWidget : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMcpStatusBarWidget) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** The native transport while it serves /mcp, else null. */
	static FMcpNativeTransport* RunningTransport();

private:
	FText GetStatusText() const;
	FSlateColor GetStatusColor() const;
	FReply OnClicked();
};
