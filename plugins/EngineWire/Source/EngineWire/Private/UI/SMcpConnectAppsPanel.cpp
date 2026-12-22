#include "UI/SMcpConnectAppsPanel.h"

#include "EngineWireRemoteAccessSettings.h"
#include "HAL/PlatformApplicationMisc.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/CoreStyle.h"
#include "UI/McpOwnerOnly.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

const FName SMcpConnectAppsPanel::TabId(TEXT("EngineWireConnectApps"));

namespace
{
FString ConnectAppsField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
{
	FString Value;
	if (Object.IsValid())
	{
		Object->TryGetStringField(Field, Value);
	}
	return Value;
}

FString ConnectAppsList(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
{
	TArray<FString> Words;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (Object.IsValid() && Object->TryGetArrayField(Field, Values))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			Words.Add(Value.IsValid() ? Value->AsString() : FString());
		}
	}
	return FString::Join(Words, TEXT(", "));
}

TSharedRef<STextBlock> ConnectAppsText(const TAttribute<FText>& Text, bool bHeading = false)
{
	return SNew(STextBlock).Text(Text).AutoWrapText(true)
		.Font(bHeading ? FCoreStyle::GetDefaultFontStyle("Bold", 12) : FCoreStyle::GetDefaultFontStyle("Regular", 10));
}

TSharedRef<SWidget> ConnectAppsCheck(const FString& Label, TFunction<bool()> Get, TFunction<void(bool)> Set, bool bEnabled = true)
{
	return SNew(SCheckBox)
		.IsEnabled(bEnabled)
		.IsChecked_Lambda([Get]() { return Get() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
		.OnCheckStateChanged_Lambda([Set](ECheckBoxState State) { Set(State == ECheckBoxState::Checked); })
		[
			SNew(STextBlock).Text(FText::FromString(Label))
		];
}
}

void SMcpConnectAppsPanel::Construct(const FArguments& InArgs)
{
	SetTag(McpOwnerOnly::Tag);
	ChildSlot
	[
		SNew(SScrollBox)
		+ SScrollBox::Slot().Padding(12.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
			[ ConnectAppsText(FText::FromString(TEXT("Connect AI apps")), true) ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 10.f)
			[ ConnectAppsText(FText::FromString(TEXT("ChatGPT and claude.ai run in the cloud. Switch this on and the editor "
				"gets its own private https address through a free tunnel (OpenTunnel, nothing to install); then make a "
				"one-time link for each app. Apps never get Python, C++ or these settings, whatever access you give them."))) ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
			[ ConnectAppsCheck(TEXT("Let AI apps in the cloud use this editor"),
				[]() { return GetDefault<UEngineWireRemoteAccessSettings>()->AllowsRemoteClients(); },
				[this](bool bOn) { SetAllowed(bOn); }) ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 12.f)
			[ ConnectAppsText(TAttribute<FText>::CreateLambda([this]()
				{
					// The problem covers the settings and, once they are usable, the listener: "On" only while it listens.
					const FString Problem = ConnectAppsField(Status, TEXT("problem"));
					const FString Url = ConnectAppsField(Status, TEXT("mcpUrl"));
					const TSharedPtr<FJsonObject>* Tunnel = nullptr;
					const bool bTunnel = Status.IsValid() && Status->TryGetObjectField(TEXT("tunnel"), Tunnel) && Tunnel;
					const FString State = bTunnel ? ConnectAppsField(*Tunnel, TEXT("state")) : FString();
					const FString TunnelError = bTunnel ? ConnectAppsField(*Tunnel, TEXT("error")) : FString();
					const TSharedPtr<FJsonObject>* Listener = nullptr;
					const bool bListening = Status.IsValid() && Status->TryGetObjectField(TEXT("listener"), Listener) && Listener
						&& ConnectAppsField(*Listener, TEXT("state")) == TEXT("listening");
					const FString Line = !Problem.IsEmpty() ? Problem
						: Url.IsEmpty() ? FString(TEXT("Off."))
						: FString::Printf(TEXT("%s Address: %s (tunnel %s)"), bListening ? TEXT("On.") : TEXT("Starting."), *Url, *State);
					// A tunnel that cannot get or keep its address says why (it keeps trying meanwhile).
					const bool bTrouble = !TunnelError.IsEmpty() && State != TEXT("online") && State != TEXT("off");
					return FText::FromString(bTrouble ? FString::Printf(TEXT("%s Tunnel: %s"), *Line, *TunnelError) : Line);
				})) ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
			[ ConnectAppsText(FText::FromString(TEXT("The next app may:"))) ]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 12.f, 0.f)
				[ ConnectAppsCheck(TEXT("Look"), []() { return true; }, [](bool) {}, false) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 12.f, 0.f)
				[ ConnectAppsCheck(TEXT("Make changes"), [this]() { return bWrite; }, [this](bool bOn) { bWrite = bOn; }) ]
				+ SHorizontalBox::Slot().AutoWidth()
				[ ConnectAppsCheck(TEXT("Delete things"), [this]() { return bDestructive; }, [this](bool bOn) { bDestructive = bOn; }) ]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
			[
				SNew(SEditableTextBox)
				.HintText(FText::FromString(TEXT("Only in this folder (optional), e.g. /Game/Levels")))
				.OnTextChanged_Lambda([this](const FText& Text) { Folder = Text.ToString().TrimStartAndEnd(); })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f).HAlign(HAlign_Left)
			[
				SNew(SButton)
				.Text_Lambda([]() { return FText::FromString(GetDefault<UEngineWireRemoteAccessSettings>()->AllowsRemoteClients()
					? TEXT("Make a one-time link") : TEXT("Switch on and make a one-time link")); })
				.OnClicked(this, &SMcpConnectAppsPanel::MakeLink)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				.Visibility_Lambda([this]() { return Link.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
				+ SHorizontalBox::Slot().FillWidth(1.f)
				[ SNew(SEditableTextBox).IsReadOnly(true).Text_Lambda([this]() { return FText::FromString(Link); }) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(6.f, 0.f, 0.f, 0.f)
				[ SNew(SButton).Text(FText::FromString(TEXT("Copy"))).OnClicked(this, &SMcpConnectAppsPanel::CopyLink) ]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
			[ ConnectAppsText(TAttribute<FText>::CreateLambda([this]() { return FText::FromString(LinkMessage); })) ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 12.f)
			[ SNew(SSeparator) ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
			[ ConnectAppsText(FText::FromString(TEXT("Connected apps")), true) ]
			+ SVerticalBox::Slot().AutoHeight()
			[ SAssignNew(AppsBox, SVerticalBox) ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f).HAlign(HAlign_Left)
			[
				SNew(SButton)
				.Text(FText::FromString(TEXT("Sign out every app and cancel open links")))
				.OnClicked(this, &SMcpConnectAppsPanel::SignOut, FString())
			]
		]
	];
	Refresh(0.0, 0.f);
	RegisterActiveTimer(1.f, FWidgetActiveTimerDelegate::CreateSP(this, &SMcpConnectAppsPanel::Refresh));
}

EActiveTimerReturnType SMcpConnectAppsPanel::Refresh(double CurrentTime, float DeltaTime)
{
	Status = McpRemoteAccess::ToolReply(TEXT("get_remote_access"), MakeShared<FJsonObject>());
	// A link asked for before the editor had its address; switching remote access off meanwhile drops it.
	bLinkWanted = bLinkWanted && GetDefault<UEngineWireRemoteAccessSettings>()->AllowsRemoteClients();
	if (bLinkWanted && !ConnectAppsField(Status, TEXT("mcpUrl")).IsEmpty())
	{
		MakeLink();
	}
	const TSharedPtr<FJsonObject> Listed = McpRemoteAccess::ToolReply(TEXT("list_remote_apps"), MakeShared<FJsonObject>());
	const TArray<TSharedPtr<FJsonValue>>* Apps = nullptr;
	if (Listed.IsValid() && Listed->TryGetArrayField(TEXT("apps"), Apps))
	{
		FString Shown;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Shown);
		FJsonSerializer::Serialize(*Apps, Writer);
		if (Shown != AppsShown)
		{
			AppsShown = Shown;
			RebuildApps(*Apps);
		}
	}
	return EActiveTimerReturnType::Continue;
}

void SMcpConnectAppsPanel::RebuildApps(const TArray<TSharedPtr<FJsonValue>>& Apps)
{
	AppsBox->ClearChildren();
	if (Apps.Num() == 0)
	{
		AppsBox->AddSlot().AutoHeight()[ ConnectAppsText(FText::FromString(TEXT("None yet."))) ];
	}
	for (const TSharedPtr<FJsonValue>& Value : Apps)
	{
		const TSharedPtr<FJsonObject> App = Value.IsValid() ? Value->AsObject() : nullptr;
		const FString Folders = ConnectAppsList(App, TEXT("folders"));
		const FString Line = FString::Printf(TEXT("%s: %s%s. Last used %s UTC."), *ConnectAppsField(App, TEXT("name")),
			*ConnectAppsList(App, TEXT("scopes")), Folders.IsEmpty() ? TEXT("") : *(TEXT(", in ") + Folders),
			*ConnectAppsField(App, TEXT("lastUsedAt")).Left(16).Replace(TEXT("T"), TEXT(" ")));
		AppsBox->AddSlot().AutoHeight().Padding(0.f, 2.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[ ConnectAppsText(FText::FromString(Line)) ]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton).Text(FText::FromString(TEXT("Sign out")))
				.OnClicked(this, &SMcpConnectAppsPanel::SignOut, ConnectAppsField(App, TEXT("id")))
			]
		];
	}
}

void SMcpConnectAppsPanel::SetAllowed(bool bAllowed)
{
	// As Project Settings would: into the project's DefaultGame.ini, picked up by the remote door within a second. The
	// owner's choice takes over from ENGINEWIRE_REMOTE_URL's for the rest of the run.
	UEngineWireRemoteAccessSettings* Settings = GetMutableDefault<UEngineWireRemoteAccessSettings>();
	Settings->bAllowRemoteClients = bAllowed;
	Settings->bAllowRemoteClientsThisRun = false;
	Settings->TryUpdateDefaultConfigFile();
	McpRemoteConfig::NoteSettingsEdited();
	Link.Reset();
	LinkMessage = bAllowed ? TEXT("Starting the tunnel: the address shows above in a few seconds.") : FString();
}

FReply SMcpConnectAppsPanel::MakeLink()
{
	// One click from off: Refresh makes the link once the editor has its address.
	const bool bWasOn = GetDefault<UEngineWireRemoteAccessSettings>()->AllowsRemoteClients();
	bLinkWanted = !bWasOn || ConnectAppsField(Status, TEXT("mcpUrl")).IsEmpty();
	if (bLinkWanted)
	{
		if (!bWasOn)
		{
			SetAllowed(true);
		}
		LinkMessage = TEXT("Getting this editor's address: the link shows here in a few seconds.");
		return FReply::Handled();
	}
	TArray<TSharedPtr<FJsonValue>> Scopes = { MakeShared<FJsonValueString>(TEXT("read")) };
	if (bWrite) Scopes.Add(MakeShared<FJsonValueString>(TEXT("write")));
	if (bDestructive) Scopes.Add(MakeShared<FJsonValueString>(TEXT("destructive")));
	const TSharedPtr<FJsonObject> Args = MakeShared<FJsonObject>();
	Args->SetArrayField(TEXT("scopes"), Scopes);
	if (!Folder.IsEmpty())
	{
		const TArray<TSharedPtr<FJsonValue>> Folders = { MakeShared<FJsonValueString>(Folder) };
		Args->SetArrayField(TEXT("folders"), Folders);
	}
	const TSharedPtr<FJsonObject> Reply = McpRemoteAccess::ToolReply(TEXT("create_connect_link"), Args);
	Link = ConnectAppsField(Reply, TEXT("link"));
	LinkMessage = Link.IsEmpty() ? ConnectAppsField(Reply, TEXT("error")) : ConnectAppsField(Reply, TEXT("message"));
	return FReply::Handled();
}

FReply SMcpConnectAppsPanel::CopyLink()
{
	FPlatformApplicationMisc::ClipboardCopy(*Link);
	return FReply::Handled();
}

FReply SMcpConnectAppsPanel::SignOut(FString Id)
{
	const TSharedPtr<FJsonObject> Args = MakeShared<FJsonObject>();
	if (!Id.IsEmpty())
	{
		Args->SetStringField(TEXT("id"), Id);
	}
	const TSharedPtr<FJsonObject> Reply = McpRemoteAccess::ToolReply(TEXT("revoke_remote_app"), Args);
	LinkMessage = ConnectAppsField(Reply, TEXT("message"));
	Link = Id.IsEmpty() ? FString() : Link;
	Refresh(0.0, 0.f);
	return FReply::Handled();
}
