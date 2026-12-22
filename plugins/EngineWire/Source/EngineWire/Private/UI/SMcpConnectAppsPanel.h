#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Widgets/SCompoundWidget.h"

class SVerticalBox;

/**
 * Connect AI apps: the owner's controls for remote access, in Tools > Connect AI Apps and first on EngineWire's two
 * Project Settings pages (the module places them). A switch lets cloud AI apps (ChatGPT, claude.ai) reach this editor
 * through the built-in tunnel; a button makes a one-time connect link to paste into the app, with the access it gets,
 * switching remote access on first when it is off; the connected apps are listed with a sign-out each. It answers
 * through the same functions as manage_tools get_remote_access, create_connect_link, list_remote_apps and
 * revoke_remote_app.
 */
class SMcpConnectAppsPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMcpConnectAppsPanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** The tab's id, registered by the module. */
	static const FName TabId;

private:
	EActiveTimerReturnType Refresh(double CurrentTime, float DeltaTime);
	void RebuildApps(const TArray<TSharedPtr<FJsonValue>>& Apps);
	void SetAllowed(bool bAllowed);
	FReply MakeLink();
	FReply CopyLink();
	FReply SignOut(FString Id);

	TSharedPtr<SVerticalBox> AppsBox;
	TSharedPtr<FJsonObject> Status;
	FString AppsShown;
	FString Link;
	FString LinkMessage;
	bool bLinkWanted = false;
	bool bWrite = true;
	bool bDestructive = false;
	FString Folder;
};
