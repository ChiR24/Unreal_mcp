#include "UI/SMcpConnectAppsPanel.h"

#include "Algo/MaxElement.h"
#include "EngineWireRemoteAccessSettings.h"
#include "HAL/PlatformApplicationMisc.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "Styling/CoreStyle.h"
#include "UI/McpOwnerOnly.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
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
	return Object.IsValid() && Object->TryGetStringField(Field, Value) ? Value : FString();
}

// A connected app: its name, what it may do and where, and its last call in this computer's time.
FString ConnectAppsLine(const FMcpRemoteGrant& App)
{
	return FString::Printf(TEXT("%s may %s. Last used %s."), *App.ClientName, *McpRemoteStore::InWords(App.Choice),
		*FText::AsDateTime(FDateTime::FromUnixTimestamp(App.LastUsedAt), EDateTimeStyle::Medium, EDateTimeStyle::Short).ToString());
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

TAttribute<EVisibility> ConnectAppsShownIf(TFunction<bool()> Test)
{
	return TAttribute<EVisibility>::CreateLambda([Test]() { return Test() ? EVisibility::Visible : EVisibility::Collapsed; });
}

bool ConnectAppsAllowed()
{
	return GetDefault<UEngineWireRemoteAccessSettings>()->AllowsRemoteClients();
}
}

void SMcpConnectAppsPanel::Construct(const FArguments& InArgs)
{
	SetTag(McpOwnerOnly::Tag);
	OnResized = InArgs._OnResized;
	// The setting's own name and tooltip: on the Remote Access page this switch stands in for its row.
	const TSharedRef<SWidget> Switch = ConnectAppsCheck(TEXT("Allow Remote Clients: AI apps in the cloud may use this editor"),
		&ConnectAppsAllowed, [this](bool bOn) { SetAllowed(bOn); });
	Switch->SetToolTipText(FindFProperty<FBoolProperty>(UEngineWireRemoteAccessSettings::StaticClass(),
		GET_MEMBER_NAME_CHECKED(UEngineWireRemoteAccessSettings, bAllowRemoteClients))->GetToolTipText());
	ChildSlot
	[
		SNew(SScrollBox)
		+ SScrollBox::Slot().Padding(12.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
			[ ConnectAppsText(FText::FromString(TEXT("Connect AI apps")), true) ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 10.f)
			[ ConnectAppsText(FText::FromString(TEXT("Let ChatGPT, claude.ai or another AI app in the cloud work in this editor. "
				"One click gives the editor its own https address through a free tunnel (OpenTunnel, nothing to install) and makes "
				"a link that signs in one app. No app gets Python, C++ or these settings, whatever access you give it."))) ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
			[ Switch ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 12.f)
			// Allowed in the project's settings alone, the status says why this machine lets no app in.
			[ ConnectAppsText(TAttribute<FText>::CreateLambda([this]()
				{ return FText::FromString(ConnectAppsAllowed() || GetDefault<UEngineWireRemoteAccessSettings>()->bAllowRemoteClients
					? ConnectAppsField(Status, TEXT("message")) : FString(TEXT("Off."))); })) ]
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
				.Text_Lambda([]() { return FText::FromString(ConnectAppsAllowed() ? TEXT("Make a one-time link")
					: TEXT("Switch on and make a one-time link")); })
				.OnClicked(this, &SMcpConnectAppsPanel::MakeLink)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				.Visibility(ConnectAppsShownIf([this]() { return !Link.IsEmpty(); }))
				+ SHorizontalBox::Slot().FillWidth(1.f)
				[ SNew(SEditableTextBox).IsReadOnly(true).Text_Lambda([this]() { return FText::FromString(Link); }) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(6.f, 0.f)
				[
					SNew(SButton).OnClicked(this, &SMcpConnectAppsPanel::CopyLink)
					.Text_Lambda([this]() { return FText::FromString(bCopied ? TEXT("Copied") : TEXT("Copy")); })
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("%d min left"),
						FMath::Max(1, FMath::CeilToInt32((LinkEnds - FPlatformTime::Seconds()) / 60.0)))); })
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
			[
				SNew(SBox).Visibility(ConnectAppsShownIf([this]() { return !LinkMessage.IsEmpty(); }))
				[ ConnectAppsText(TAttribute<FText>::CreateLambda([this]() { return FText::FromString(LinkMessage); })) ]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				// Nothing to list or sign out while remote access is off and no app was ever let in.
				SNew(SVerticalBox)
				.Visibility(ConnectAppsShownIf([this]() { return AppsListed > 0 || ConnectAppsAllowed(); }))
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
		]
	];
	Refresh(0.0, 0.f);
	RegisterActiveTimer(1.f, FWidgetActiveTimerDelegate::CreateSP(this, &SMcpConnectAppsPanel::Refresh));
}

void SMcpConnectAppsPanel::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	const float Height = static_cast<float>(GetDesiredSize().Y);
	if (Height != ShownHeight)
	{
		ShownHeight = Height;
		OnResized.ExecuteIfBound();
	}
}

EActiveTimerReturnType SMcpConnectAppsPanel::Refresh(double CurrentTime, float DeltaTime)
{
	Status = McpRemoteAccess::ToolReply(TEXT("get_remote_access"), MakeShared<FJsonObject>());
	// A link asked for before the editor had its address; switching remote access off meanwhile drops it.
	bLinkWanted = bLinkWanted && ConnectAppsAllowed();
	if (bLinkWanted && !ConnectAppsField(Status, TEXT("mcpUrl")).IsEmpty())
	{
		MakeLink();
	}
	// A spent link signs no one in, so it is not left here to be copied.
	if (!Link.IsEmpty() && !McpRemoteStore::PeekLink(Link.Mid(McpRemoteConfig::FindConnectCode(Link))))
	{
		Link.Reset();
		LinkMessage = TEXT("That link is used up or out of time. Make a new one for the next app.");
	}
	const TArray<FMcpRemoteGrant> Apps = McpRemoteStore::ListGrants();
	const FString Shown = FString::JoinBy(Apps, TEXT("\n"), [](const FMcpRemoteGrant& App) { return App.Id + ConnectAppsLine(App); });
	if (AppsListed != INDEX_NONE && Shown == AppsShown)
	{
		return EActiveTimerReturnType::Continue;
	}
	if (AppsListed != INDEX_NONE && Apps.Num() > AppsListed && Link.IsEmpty())
	{
		LinkMessage = FString::Printf(TEXT("%s is connected. Make a new link for the next app."),
			*Algo::MaxElementBy(Apps, &FMcpRemoteGrant::CreatedAt)->ClientName);
	}
	AppsShown = Shown;
	AppsListed = Apps.Num();
	AppsBox->ClearChildren();
	if (Apps.Num() == 0)
	{
		AppsBox->AddSlot().AutoHeight()[ ConnectAppsText(FText::FromString(TEXT("None yet."))) ];
	}
	for (const FMcpRemoteGrant& App : Apps)
	{
		AppsBox->AddSlot().AutoHeight().Padding(0.f, 2.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[ ConnectAppsText(FText::FromString(ConnectAppsLine(App))) ]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton).Text(FText::FromString(TEXT("Sign out")))
				.OnClicked(this, &SMcpConnectAppsPanel::SignOut, App.Id)
			]
		];
	}
	return EActiveTimerReturnType::Continue;
}

void SMcpConnectAppsPanel::SetAllowed(bool bAllowed)
{
	// As Project Settings would: into the project's DefaultGame.ini and this machine's switch, picked up by the remote
	// door within a second. The owner's choice takes over from ENGINEWIRE_REMOTE_URL's for the rest of the run.
	UEngineWireRemoteAccessSettings* Settings = GetMutableDefault<UEngineWireRemoteAccessSettings>();
	Settings->bAllowRemoteClients = bAllowed;
	Settings->bAllowRemoteClientsThisRun = false;
	Settings->TryUpdateDefaultConfigFile();
	LinkMessage = McpRemoteConfig::SetOnForThisMachine(bAllowed);
	McpRemoteConfig::NoteSettingsEdited();
	Link.Reset();
	Refresh(0.0, 0.f);
}

FReply SMcpConnectAppsPanel::MakeLink()
{
	bLinkWanted = false;
	bCopied = false;
	TArray<TSharedPtr<FJsonValue>> Scopes = { MakeShared<FJsonValueString>(TEXT("read")) };
	if (bWrite) Scopes.Add(MakeShared<FJsonValueString>(TEXT("write")));
	if (bDestructive) Scopes.Add(MakeShared<FJsonValueString>(TEXT("destructive")));
	const TSharedPtr<FJsonObject> Args = MakeShared<FJsonObject>();
	Args->SetArrayField(TEXT("scopes"), Scopes);
	if (!Folder.IsEmpty()) Args->SetArrayField(TEXT("folders"), { MakeShared<FJsonValueString>(Folder) });
	const TSharedPtr<FJsonObject> Reply = McpRemoteAccess::ToolReply(TEXT("create_connect_link"), Args);
	Link = ConnectAppsField(Reply, TEXT("link"));
	LinkMessage = ConnectAppsField(Reply, Link.IsEmpty() ? TEXT("error") : TEXT("message"));
	double Seconds = 0.0;
	Reply->TryGetNumberField(TEXT("expiresInSeconds"), Seconds);
	LinkEnds = FPlatformTime::Seconds() + Seconds;
	// The choices are good and only the address is missing: one click from off switches remote access on, and Refresh makes
	// the link once the editor has its address. A mistyped folder was refused above, with nothing switched on.
	const bool bOff = !ConnectAppsAllowed();
	if (ConnectAppsField(Reply, TEXT("errorCode")) == TEXT("REMOTE_ACCESS_OFF") && (bOff || ConnectAppsField(Status, TEXT("mcpUrl")).IsEmpty()))
	{
		if (bOff)
		{
			SetAllowed(true);
		}
		bLinkWanted = true;
		// After what SetAllowed had to say, if anything (a switch that could not be saved).
		LinkMessage = (bOff && !LinkMessage.IsEmpty() ? LinkMessage + TEXT(" ") : FString())
			+ TEXT("The link shows here as soon as this editor has its address.");
	}
	return FReply::Handled();
}

FReply SMcpConnectAppsPanel::CopyLink()
{
	FPlatformApplicationMisc::ClipboardCopy(*Link);
	bCopied = true;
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
	const FString Error = ConnectAppsField(Reply, TEXT("error"));
	LinkMessage = !Error.IsEmpty() ? Error : Id.IsEmpty() ? FString(TEXT("Every app is signed out, and open links are cancelled."))
		: FString(TEXT("The app is signed out."));
	Link = Id.IsEmpty() ? FString() : Link;
	Refresh(0.0, 0.f);
	return FReply::Handled();
}
