#include "UI/McpSettingsPage.h"

#include "Algo/Find.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "EngineWireRemoteAccessSettings.h"
#include "EngineWireSettings.h"
#include "EngineWireWriteContractsSettings.h"
#include "HAL/FileManager.h"
#include "IDetailCustomization.h"
#include "IDetailGroup.h"
#include "IPropertyUtilities.h"
#include "ISettingsCategory.h"
#include "ISettingsContainer.h"
#include "ISettingsModule.h"
#include "ISettingsSection.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "UI/SMcpSettingsHome.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
const FName SettingsPageClass(TEXT("EngineWireSettings"));

// The groups of Advanced, in this order: each is a Category of the settings, with a word on what it is for. A category
// missing here gets its group too, after these.
struct FSettingsPageGroup
{
	const TCHAR* Category;
	const TCHAR* For;
};
const FSettingsPageGroup SettingsPageGroups[] = {
	{ TEXT("Local Server"), TEXT("The port, and how much one app may ask a minute") },
	{ TEXT("Remote Access"), TEXT("How cloud apps reach this editor and sign in") },
	{ TEXT("Safety"), TEXT("Keys, keys that may do less, and when to ask you") },
	{ TEXT("Epic MCP"), TEXT("Work together with Epic's own Unreal MCP") },
	{ TEXT("Write Contracts"), TEXT("Check each change against what such changes should do") },
	{ TEXT("Renders and Recordings"), TEXT("The most a movie render or a take may ask for") },
	{ TEXT("WebSocket"), TEXT("A second way in, for other plugins. AI apps do not need it") },
};

// The objects whose settings stand on the page, its own first.
TArray<UObject*> SettingsPageObjects()
{
	return { GetMutableDefault<UEngineWireSettings>(), GetMutableDefault<UEngineWireRemoteAccessSettings>(), GetMutableDefault<UEngineWireWriteContractsSettings>() };
}

// Import and Export at the top of a page work on the page's own object alone: here, on all it shows.
void SettingsPageFiles()
{
	const TSharedPtr<ISettingsContainer> Project = FModuleManager::LoadModuleChecked<ISettingsModule>("Settings").GetContainer("Project");
	const TSharedPtr<ISettingsCategory> Plugins = Project ? Project->GetCategory("Plugins") : nullptr;
	const TSharedPtr<ISettingsSection> Section = Plugins ? Plugins->GetSection(SettingsPageClass, true) : nullptr;
	if (!Section)
	{
		return;
	}
	Section->OnExport().BindLambda([](const FString& File)
	{
		// Each into a file of its own, then joined: saved into one file, each would take the place of the one before.
		const FString Part = FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("EngineWireExport"), TEXT(".ini"));
		FString All;
		for (UObject* Object : SettingsPageObjects())
		{
			FString Text;
			Object->SaveConfig(CPF_Config, *Part);
			FFileHelper::LoadFileToString(Text, *Part);
			IFileManager::Get().Delete(*Part);
			GConfig->UnloadFile(Part);
			All += Text;
		}
		return FFileHelper::SaveStringToFile(All, *File);
	});
	Section->OnImport().BindLambda([](const FString& File)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *File))
		{
			return false;
		}
		for (UObject* Object : SettingsPageObjects())
		{
			// A file from before the pages were one holds one object's settings: the others stay as they are.
			if (Text.Contains(FString::Printf(TEXT("[%s]"), *Object->GetClass()->GetPathName())))
			{
				Object->LoadConfig(Object->GetClass(), *File, UE::LCPF_PropagateToInstances);
				Object->TryUpdateDefaultConfigFile();
				Object->PostEditChange(); // what follows the settings hears of it
			}
		}
		return true;
	});
}

class FMcpSettingsPage final : public IDetailCustomization
{
public:
	virtual void CustomizeDetails(IDetailLayoutBuilder& Page) override
	{
		SettingsPageFiles();
		const TSharedRef<IPropertyHandle> Enabled = Page.GetProperty(GET_MEMBER_NAME_CHECKED(UEngineWireSettings, bEnableNativeMCP));
		Page.HideProperty(Enabled); // the switch in the first line
		Page.EditCategory(TEXT("Connect"), FText::FromString(TEXT("Connect your AI")), ECategoryPriority::Important)
			.AddCustomRow(FText::FromString(TEXT("Enable Native MCP Server, Allow Remote Clients, Connect AI apps, one-time link, copy setup, ")
				TEXT("remote URL, OpenTunnel, ChatGPT, Claude Code, Cursor, sign out")))
			.WholeRowContent()[ SNew(SMcpSettingsHome).Enabled(Enabled)
				.OnResized(FSimpleDelegate::CreateSP(Page.GetPropertyUtilities(), &IPropertyUtilities::RequestRefresh)) ];

		if (IDetailPropertyRow* Notes = Page.EditDefaultProperty(Page.GetProperty(GET_MEMBER_NAME_CHECKED(UEngineWireSettings, NativeMCPInstructions))))
		{
			Notes->CustomWidget().WholeRowContent()[ NotesBox(Notes->GetPropertyHandle().ToSharedRef()) ];
			Page.EditCategory(TEXT("Notes for your AI"), FText::FromString(TEXT("Notes for your AI")));
		}

		// Every other setting, by its Category, in Advanced.
		TMap<FName, TArray<TSharedPtr<IPropertyHandle>>> Rows;
		for (const FSettingsPageGroup& Group : SettingsPageGroups)
		{
			Rows.Add(FName(Group.Category));
		}
		for (UObject* Object : SettingsPageObjects())
		{
			for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
			{
				const FName Name = It->GetFName();
				const FName Category(*It->GetMetaData(TEXT("Category")));
				if (It->HasAnyPropertyFlags(CPF_Edit) && Name != GET_MEMBER_NAME_CHECKED(UEngineWireSettings, NativeMCPInstructions)
					&& Name != GET_MEMBER_NAME_CHECKED(UEngineWireSettings, bEnableNativeMCP)
					&& Name != GET_MEMBER_NAME_CHECKED(UEngineWireRemoteAccessSettings, bAllowRemoteClients))  // the cloud card's switch
				{
					Rows.FindOrAdd(Category).Add(Object->IsA<UEngineWireSettings>() ? TSharedPtr<IPropertyHandle>(Page.GetProperty(Name))
						: Page.AddObjectPropertyData(MakeArrayView(&Object, 1), Name));
				}
			}
		}
		IDetailCategoryBuilder& Advanced = Page.EditCategory(TEXT("Advanced"), FText::FromString(TEXT("Advanced")), ECategoryPriority::Uncommon);
		Advanced.InitiallyCollapsed(true);
		Advanced.HeaderContent(SNew(SBox).HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(FMargin(0.f, 0.f, 12.f, 0.f))
			[ GroupText(TEXT("The defaults suit most projects"), true) ]);
		for (const TPair<FName, TArray<TSharedPtr<IPropertyHandle>>>& Row : Rows)
		{
			const FSettingsPageGroup* Known = Algo::FindByPredicate(SettingsPageGroups, [&Row](const FSettingsPageGroup& Each) { return Row.Key == FName(Each.Category); });
			const FText Name = FText::FromName(Row.Key);
			IDetailGroup& Group = Advanced.AddGroup(Row.Key, Name);
			Group.HeaderRow().FilterString(Name)
				.NameContent()[ GroupText(*Row.Key.ToString(), false) ]
				.ValueContent().MaxDesiredWidth(TOptional<float>())[ GroupText(Known ? Known->For : TEXT(""), true) ];
			for (const TSharedPtr<IPropertyHandle>& Setting : Row.Value)
			{
				if (Setting && Setting->IsValidHandle())
				{
					Group.AddPropertyRow(Setting.ToSharedRef());
				}
			}
		}
	}

private:
	// The notes as a text to write in, as wide as the page.
	static TSharedRef<SWidget> NotesBox(const TSharedRef<IPropertyHandle>& Notes)
	{
		const auto Saved = [Notes]() { FString Text; Notes->GetValue(Text); return Text.Replace(TEXT("\r\n"), TEXT("\n")); };
		return SNew(SBox).HeightOverride(96.f).Padding(FMargin(6.f, 8.f))
			[
				SNew(SMultiLineEditableTextBox).AutoWrapText(true).ToolTipText(Notes->GetToolTipText())
				.HintText(FText::FromString(TEXT("What every app should know about this project: where things are, how you name them, what to leave alone.")))
				.Text_Lambda([Saved]() { return FText::FromString(Saved()); })
				.OnTextCommitted_Lambda([Notes, Saved](const FText& Text, ETextCommit::Type)
				{
					// Leaving the box commits too: only a text that differs is a change.
					const FString Typed = Text.ToString().Replace(TEXT("\r\n"), TEXT("\n"));
					if (!Typed.Equals(Saved(), ESearchCase::CaseSensitive))
					{
						Notes->SetValue(Typed);
					}
				})
			];
	}

	static TSharedRef<SWidget> GroupText(const TCHAR* Text, bool bQuiet)
	{
		return SNew(STextBlock).Text(FText::FromString(Text))
			.Font(bQuiet ? IDetailLayoutBuilder::GetDetailFont() : IDetailLayoutBuilder::GetDetailFontBold())
			.ColorAndOpacity(bQuiet ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground());
	}
};
}

namespace McpSettingsPage
{
void Register()
{
	FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").RegisterCustomClassLayout(SettingsPageClass,
		FOnGetDetailCustomizationInstance::CreateLambda([]() -> TSharedRef<IDetailCustomization> { return MakeShared<FMcpSettingsPage>(); }));
}

void Unregister()
{
	if (FPropertyEditorModule* Details = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
	{
		Details->UnregisterCustomClassLayout(SettingsPageClass);
	}
}

void Open()
{
	if (ISettingsModule* Settings = FModuleManager::LoadModulePtr<ISettingsModule>("Settings"))
	{
		Settings->ShowViewer("Project", "Plugins", SettingsPageClass);
	}
}
}
