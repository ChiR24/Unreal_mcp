#include "UI/SMcpSettingsHome.h"

#include "Algo/AllOf.h"
#include "Brushes/SlateDynamicImageBrush.h"
#include "Core/Module/McpOwnPlugin.h"
#include "Core/Subsystem/McpNativePort.h"
#include "Editor.h"
#include "EngineWireSettings.h"
#include "EngineWireSubsystem.h"
#include "McpConnectionManager.h"
#include "Foundation/BridgeHelpers/Security/McpCapToken.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformProcess.h"
#include "MCP/Transport/McpNativeTransport.h"
#include "PropertyHandle.h"
#include "UI/McpOwnerOnly.h"
#include "UI/McpSettingsLook.h"
#include "UI/SMcpConnectAppsPanel.h"
#include "UI/SMcpStatusBarWidget.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Layout/SWrapBox.h"

namespace
{
bool SettingsHomeServes()
{
	return McpNativePort::Listening() > 0;
}

SMcpSettingsHome::FServerLine SettingsHomeLine()
{
	const UEngineWireSettings* Settings = GetDefault<UEngineWireSettings>();
	const FMcpNativeTransport* Transport = SMcpStatusBarWidget::RunningTransport();
	auto Line = SMcpSettingsHome::DescribeServer(Settings->bEnableNativeMCP, McpNativePort::Listening(), McpNativePort::Requested(*Settings),
		Transport ? Transport->GetActiveSessionCount() : 0);
	const UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	const TArray<int32> Ports = Subsystem && Subsystem->ConnectionManager ? Subsystem->ConnectionManager->GetListeningPorts() : TArray<int32>();
	Line.Detail += TEXT("\n") + SMcpSettingsHome::DescribeBridge(Ports);
	return Line;
}

// The key as a setup holds it. One typed by hand may hold what a terminal or JSON reads as its own: the user puts that in.
FString SettingsHomeKey(const FString& Key)
{
	return Algo::AllOf(Key, [](TCHAR C) { return FChar::IsAlnum(C) || C == TEXT('-') || C == TEXT('_') || C == TEXT('.'); }) ? Key : FString(TEXT("<token>"));
}
}

void SMcpSettingsHome::Construct(const FArguments& InArgs)
{
	SetTag(McpOwnerOnly::Tag);
	OnResized = InArgs._OnResized;
	const TSharedPtr<IPlugin> Plugin = McpOwnPlugin();
	Ring = MakeShared<FSlateDynamicImageBrush>(FName(*((Plugin ? Plugin->GetBaseDir() : FString()) / TEXT("Resources/Icon128.png"))), FVector2D(48.f, 48.f));
	// The cards stand side by side, each as wide as the other, where there is room for both; else one below the other.
	const auto CardWidth = [this]() -> FOptionalSize
	{
		const float Room = static_cast<float>(GetTickSpaceGeometry().GetLocalSize().X) - 12.f;
		return Room <= 0.f ? 400.f : Room < 800.f ? Room : FMath::FloorToFloat((Room - 12.f) / 2.f);
	};
	ChildSlot.Padding(6.f, 8.f, 6.f, 12.f)
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[ FirstLine(InArgs._Enabled) ]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(12.f, 0.f))
			+ SWrapBox::Slot()[ SNew(SBox).WidthOverride_Lambda(CardWidth)[ LocalCard() ] ]
			+ SWrapBox::Slot()[ SNew(SBox).WidthOverride_Lambda(CardWidth)[ SNew(SMcpConnectAppsPanel) ] ]
		]
	];
}

void SMcpSettingsHome::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	const float Height = static_cast<float>(GetDesiredSize().Y);
	if (Height != ShownHeight)
	{
		ShownHeight = Height;
		OnResized.ExecuteIfBound();
	}
}

TSharedRef<SWidget> SMcpSettingsHome::FirstLine(const TSharedPtr<IPropertyHandle>& Enabled) const
{
	using namespace McpSettingsLook;
	static const FSlateRoundedBoxBrush Open(FStyleColors::Recessed, 8.f, FStyleColors::AccentGreen, 1.f), Off(FStyleColors::Recessed, 8.f, FStyleColors::Dropdown, 1.f),
		Stuck(FStyleColors::Recessed, 8.f, FStyleColors::Warning, 1.f); // on, but nothing listens
	return SNew(SBorder).Padding(FMargin(18.f, 12.f))
		.BorderImage_Lambda([]() -> const FSlateBrush* { return SettingsHomeServes() ? &Open : GetDefault<UEngineWireSettings>()->bEnableNativeMCP ? &Stuck : &Off; })
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				// The plugin's glowing ring, dark while nothing comes through it.
				SNew(SImage).Image(Ring.Get()).ColorAndOpacity_Lambda([]() { return FSlateColor(SettingsHomeServes() ? FLinearColor::White : FLinearColor(0.1f, 0.1f, 0.1f)); })
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(16.f, 0.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[ Title(TAttribute<FText>::CreateLambda([]() { return FText::FromString(SettingsHomeLine().Title); })) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
				[ Words(TAttribute<FText>::CreateLambda([]() { return FText::FromString(SettingsHomeLine().Detail); })) ]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				Switch(Enabled->GetProperty(), []() { return GetDefault<UEngineWireSettings>()->bEnableNativeMCP; },
					[Enabled](bool bOn) { Enabled->SetValue(bOn); })
			]
		];
}

TSharedRef<SWidget> SMcpSettingsHome::LocalCard()
{
	using namespace McpSettingsLook;
	const auto Say = [](const TCHAR* Text) { return FText::FromString(Text); };
	const auto CopyButton = [this, Say](const TCHAR* Name, bool bClaudeCode)
	{
		return SNew(SButton).Text(Say(Name)).IsEnabled_Lambda(&SettingsHomeServes)
			.OnClicked_Lambda([this, bClaudeCode]() { return CopySetup(bClaudeCode); });
	};
	return Card(Say(TEXT("On this computer")), Say(TEXT("Claude Code, Cursor and other apps installed here")), &SettingsHomeServes, SNullWidget::NullWidget,
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[ Words(Say(TEXT("Click your app, then paste what was copied. Each app needs this once."))) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 14.f, 0.f, 0.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)[ CopyButton(TEXT("Copy for Claude Code"), true) ]
			+ SHorizontalBox::Slot().AutoWidth()[ CopyButton(TEXT("Copy for Cursor and others"), false) ]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
		[
			SNew(SBox).Visibility(ShownIf([this]() { return !Copied.IsEmpty(); }))
			[ Words(TAttribute<FText>::CreateLambda([this]() { return Copied; })) ]
		]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0.f, 8.f, 0.f, 0.f)
		[
			SNew(SHyperlink).Text(Say(TEXT("How to connect any other app")))
			.OnNavigate_Lambda([]() { FPlatformProcess::LaunchURL(TEXT("https://github.com/ChiR24/Unreal_mcp/wiki/Connecting-Clients"), nullptr, nullptr); })
		]);
}

FReply SMcpSettingsHome::CopySetup(bool bClaudeCode)
{
	const UEngineWireSettings* Settings = GetDefault<UEngineWireSettings>();
	const FString Key = Settings->bRequireCapabilityToken ? McpCapabilityTokenStore::ResolveEffectiveToken(Settings, false) : FString();
	const int32 Port = McpNativePort::Listening();
	const FString Setup = bClaudeCode ? SetupForClaudeCode(Port, Key) : SetupForOthers(Port, Key);
	FPlatformApplicationMisc::ClipboardCopy(*Setup);
	Copied = FText::FromString(FString(bClaudeCode ? TEXT("Copied. Run it once in a terminal, in your project's folder.")
		: TEXT("Copied. Paste it into your app's MCP settings; for Cursor that is the file .cursor/mcp.json in your user folder."))
		+ (Setup.Contains(TEXT("<token>")) ? TEXT(" Put your Capability Token where it says <token>.") : TEXT(""))
		+ (Key.IsEmpty() ? TEXT("") : TEXT(" It holds this project's key: treat it like a password.")));
	return FReply::Handled();
}

FString SMcpSettingsHome::DescribeBridge(const TArray<int32>& Ports)
{
	if (Ports.IsEmpty()) return TEXT("WebSocket bridge: not listening.");
	const FString List = FString::JoinBy(Ports, TEXT(", "), [](int32 Port) { return FString::FromInt(Port); });
	return FString::Printf(TEXT("WebSocket bridge: listening on %s. Controlled separately by Always Listen."), *List);
}

SMcpSettingsHome::FServerLine SMcpSettingsHome::DescribeServer(bool bOn, int32 Listening, int32 Requested, int32 Connections)
{
	if (!bOn)
	{
		return Listening > 0 ? FServerLine{ TEXT("Native MCP is still on"), TEXT("It goes off when the editor restarts. Until then, apps can use it.") }
			: FServerLine{ TEXT("Native MCP is off"), TEXT("The native MCP server is not accepting connections.") };
	}
	if (Listening == 0)
	{
		return { TEXT("Native MCP is not running"), TEXT("Restart the editor to start it. If it still does not run, another program has its port, most likely ")
			TEXT("another editor: set Native MCP Port to 0 (Advanced, Local Server).") };
	}
	// 0 asks for a port of the project's own, which is 49152 or higher (McpEndpointFile::ProjectPort).
	const bool bMoves = Requested == 0 ? Listening < 49152 : Requested != Listening;
	return { TEXT("Native MCP is on"), FString::Printf(TEXT("Open on port %d. %s%s"), Listening,
		*(Connections == 0 ? FString(TEXT("No app is connected.")) : FString::Printf(TEXT("%d %s."), Connections, Connections == 1 ? TEXT("connection") : TEXT("connections"))),
		bMoves ? TEXT(" Restart the editor to move it to the new port.") : TEXT("")) };
}

FString SMcpSettingsHome::SetupForClaudeCode(int32 Port, const FString& Key)
{
	return FString::Printf(TEXT("claude mcp add --transport http unreal-engine http://127.0.0.1:%d/mcp"), Port)
		+ (Key.IsEmpty() ? FString() : FString::Printf(TEXT(" --header \"X-MCP-Capability-Token: %s\""), *SettingsHomeKey(Key)));
}

FString SMcpSettingsHome::SetupForOthers(int32 Port, const FString& Key)
{
	const FString Header = Key.IsEmpty() ? FString()
		: FString::Printf(TEXT(",\n      \"headers\": { \"X-MCP-Capability-Token\": \"%s\" }"), *SettingsHomeKey(Key));
	return FString::Printf(TEXT("{\n  \"mcpServers\": {\n    \"unreal-engine\": {\n      \"url\": \"http://127.0.0.1:%d/mcp\"%s\n    }\n  }\n}\n"), Port, *Header);
}
