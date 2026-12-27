#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class IPropertyHandle;
struct FSlateDynamicImageBrush;

/**
 * What EngineWire's settings page opens with (UI/McpSettingsPage.h): the native MCP switch, the live WebSocket
 * listener status, and the two ways into MCP, a card each. "On this computer" copies what a local app needs, ready to paste; "In the
 * cloud" is SMcpConnectAppsPanel.
 */
class SMcpSettingsHome : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMcpSettingsHome) {}
		/** Enable Native MCP Server: set through the page, so that it is undone and saved as every other setting. */
		SLATE_ARGUMENT(TSharedPtr<IPropertyHandle>, Enabled)
		/** Called when this has grown or shrunk: the list it is a row of lays its rows out again only when asked. */
		SLATE_EVENT(FSimpleDelegate, OnResized)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	/** The first line: how things stand, and a sentence on it. */
	struct FServerLine
	{
		FString Title;
		FString Detail;
	};
	/** bOn: Enable Native MCP Server. Listening: the port served now, 0 for none. Requested: the port the settings ask for
	 *  at the next start, 0 for one of the project's own. */
	static FServerLine DescribeServer(bool bOn, int32 Listening, int32 Requested, int32 Connections);
	static FString DescribeBridge(const TArray<int32>& Ports);

	/** What an app on this computer needs to come in on Port: a command for Claude Code, the JSON entry most others read.
	 *  Key: the capability token, empty where the settings ask for none. */
	static FString SetupForClaudeCode(int32 Port, const FString& Key);
	static FString SetupForOthers(int32 Port, const FString& Key);

private:
	TSharedRef<SWidget> FirstLine(const TSharedPtr<IPropertyHandle>& Enabled) const;
	TSharedRef<SWidget> LocalCard();
	FReply CopySetup(bool bClaudeCode);

	TSharedPtr<FSlateDynamicImageBrush> Ring;
	FText Copied;
	FSimpleDelegate OnResized;
	float ShownHeight = 0.f;
};
