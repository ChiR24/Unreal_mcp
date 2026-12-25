#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Widgets/SCompoundWidget.h"

class SVerticalBox;

/**
 * Connect AI apps: the card "In the cloud" on EngineWire's settings page (UI/McpSettingsPage.h), the owner's controls for
 * remote access. A switch lets cloud AI apps (ChatGPT, claude.ai) reach this editor through the built-in tunnel; a button
 * makes a one-time connect link to paste into the app, with the access it gets, switching remote access on first when it is
 * off, and shows it until an app has used it or its time is up; the connected apps are listed with a sign-out each. It works
 * through what manage_tools' remote access actions call.
 */
class SMcpConnectAppsPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMcpConnectAppsPanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	EActiveTimerReturnType Refresh(double CurrentTime, float DeltaTime);
	void SetAllowed(bool bAllowed);
	FReply MakeLink();
	FReply CopyLink();
	FReply SignOut(FString Id);
	FString Message() const { return SwitchProblem + (SwitchProblem.IsEmpty() || LinkMessage.IsEmpty() ? TEXT("") : TEXT("\n")) + LinkMessage; }

	TSharedPtr<SVerticalBox> AppsBox;
	TSharedPtr<FJsonObject> Status;
	FString AppsShown;              // the apps listed, one a line
	int32 AppsListed = INDEX_NONE;  // how many; not listed yet
	FString Link;
	FString LinkMessage;
	FString SwitchProblem;          // that the last switch here could not be saved: it stays beside what a link says
	double LinkEnds = 0.0;
	bool bCopied = false;
	bool bLinkWanted = false;
	int32 Access = 1;               // what the next app may do: 0 looks, 1 makes changes too, 2 deletes too
	FString Folder;
};
