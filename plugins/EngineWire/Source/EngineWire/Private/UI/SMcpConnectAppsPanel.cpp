#include "UI/SMcpConnectAppsPanel.h"

#include "Algo/MaxElement.h"
#include "Core/Subsystem/McpNativePort.h"
#include "EngineWireRemoteAccessSettings.h"
#include "HAL/PlatformApplicationMisc.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "UI/McpOwnerOnly.h"
#include "UI/McpSettingsLook.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSegmentedControl.h"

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

bool ConnectAppsAllowed()
{
	return GetDefault<UEngineWireRemoteAccessSettings>()->AllowsRemoteClients();
}
}

void SMcpConnectAppsPanel::Construct(const FArguments& InArgs)
{
	SetTag(McpOwnerOnly::Tag);
	using namespace McpSettingsLook;
	const auto Say = [](const TCHAR* Text) { return FText::FromString(Text); };
	const TSharedRef<SWidget> OnOff = Switch(FindFProperty<FBoolProperty>(UEngineWireRemoteAccessSettings::StaticClass(),
		GET_MEMBER_NAME_CHECKED(UEngineWireRemoteAccessSettings, bAllowRemoteClients)), &ConnectAppsAllowed, [this](bool bOn) { SetAllowed(bOn); });
	ChildSlot
	[
		Card(Say(TEXT("In the cloud")), Say(TEXT("ChatGPT, claude.ai and other apps on the web")),
			[]() { return McpRemoteConfig::Get().bEnabled; }, OnOff,
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			// Allowed in the project's settings alone, the status says why this machine lets no app in.
			[ Words(TAttribute<FText>::CreateLambda([this]()
				{ return FText::FromString(ConnectAppsAllowed() || GetDefault<UEngineWireRemoteAccessSettings>()->bAllowRemoteClients
					? ConnectAppsField(Status, TEXT("message")) : FString(TEXT("Off: nothing on the internet reaches this editor."))); })) ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 14.f, 0.f, 6.f)
			[ Quiet(Say(TEXT("The next app may"))) ]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
			[
				SNew(SSegmentedControl<int32>)
				.Value_Lambda([this]() { return Access; })
				.OnValueChanged_Lambda([this](int32 Chosen) { Access = Chosen; })
				+ SSegmentedControl<int32>::Slot(0).Text(Say(TEXT("Only look")))
				.ToolTip(Say(TEXT("Read the project and take pictures of it.")))
				+ SSegmentedControl<int32>::Slot(1).Text(Say(TEXT("Make changes")))
				.ToolTip(Say(TEXT("Look, build and edit.")))
				+ SSegmentedControl<int32>::Slot(2).Text(Say(TEXT("Also delete")))
				.ToolTip(Say(TEXT("Look, build, edit and delete.")))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
			[
				SNew(SEditableTextBox)
				.HintText(Say(TEXT("Only in this folder (optional), e.g. /Game/Levels")))
				.OnTextChanged_Lambda([this](const FText& Text) { Folder = Text.ToString().TrimStartAndEnd(); })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 12.f, 0.f, 0.f).HAlign(HAlign_Left)
			[
				SNew(SButton)
				.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("PrimaryButton"))
				.ToolTipText(Say(TEXT("A link that signs in one app, for 10 minutes. No app gets Python, C++ or these settings, ")
					TEXT("whatever you allow.")))
				.Text_Lambda([]() { return FText::FromString(ConnectAppsAllowed() ? TEXT("Make a one-time link")
					: TEXT("Switch on and make a one-time link")); })
				.IsEnabled_Lambda([]() { return McpNativePort::Listening() > 0; }) // else there is nothing to link to
				.OnClicked(this, &SMcpConnectAppsPanel::MakeLink)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				.Visibility(ShownIf([this]() { return !Link.IsEmpty(); }))
				+ SHorizontalBox::Slot().FillWidth(1.f)
				[ SNew(SEditableTextBox).IsReadOnly(true).Text_Lambda([this]() { return FText::FromString(Link); }) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(6.f, 0.f)
				[
					SNew(SButton).OnClicked(this, &SMcpConnectAppsPanel::CopyLink)
					.Text_Lambda([this]() { return FText::FromString(bCopied ? TEXT("Copied") : TEXT("Copy")); })
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).Text(Say(TEXT("Cancel"))).ToolTipText(Say(TEXT("Nobody can use the link any more.")))
					.OnClicked_Lambda([this]() { McpRemoteStore::ClearLinks(); Link.Reset(); LinkMessage.Reset(); return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6.f, 0.f, 0.f, 0.f)
				[
					SNew(STextBlock).Text_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("%d min left"),
						FMath::Max(1, FMath::CeilToInt32((LinkEnds - FPlatformTime::Seconds()) / 60.0)))); })
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
			[
				SNew(SBox).Visibility(ShownIf([this]() { return !Message().IsEmpty(); }))
				[ Words(TAttribute<FText>::CreateLambda([this]() { return FText::FromString(Message()); })) ]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SVerticalBox)
				.Visibility(ShownIf([this]() { return AppsListed > 0; }))
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 14.f, 0.f, 4.f)
				[ Quiet(Say(TEXT("Connected apps"))) ]
				+ SVerticalBox::Slot().AutoHeight()
				[ SAssignNew(AppsBox, SVerticalBox) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f).HAlign(HAlign_Right)
				[
					SNew(SButton)
					.Visibility(ShownIf([this]() { return AppsListed > 1; }))
					.Text(Say(TEXT("Sign out every app and cancel open links")))
					.OnClicked(this, &SMcpConnectAppsPanel::SignOut, FString())
				]
			])
	];
	Refresh(0.0, 0.f);
	RegisterActiveTimer(1.f, FWidgetActiveTimerDelegate::CreateSP(this, &SMcpConnectAppsPanel::Refresh));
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
	for (const FMcpRemoteGrant& App : Apps)
	{
		AppsBox->AddSlot().AutoHeight().Padding(0.f, 2.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[ McpSettingsLook::Words(FText::FromString(ConnectAppsLine(App))) ]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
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
	SwitchProblem = McpRemoteConfig::SetOnForThisMachine(bAllowed);
	McpRemoteConfig::NoteSettingsEdited();
	Link.Reset();
	LinkMessage.Reset();
	Refresh(0.0, 0.f);
}

FReply SMcpConnectAppsPanel::MakeLink()
{
	bLinkWanted = false;
	bCopied = false;
	TArray<TSharedPtr<FJsonValue>> Scopes = { MakeShared<FJsonValueString>(TEXT("read")) };
	if (Access > 0) Scopes.Add(MakeShared<FJsonValueString>(TEXT("write")));
	if (Access > 1) Scopes.Add(MakeShared<FJsonValueString>(TEXT("destructive")));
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
		LinkMessage = TEXT("The link shows here as soon as this editor has its address.");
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
