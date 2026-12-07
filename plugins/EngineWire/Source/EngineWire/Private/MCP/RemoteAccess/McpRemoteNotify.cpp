// The owner's approval of a sign-in in the editor: a notification that shows the sign-in's code, so the owner approves
// the one they started in their browser and not one a stranger started at the same time.
#include "MCP/RemoteAccess/OAuth/McpRemoteEndpoints.h"

#include "Async/Async.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "Misc/ScopeLock.h"
#include "Widgets/Notifications/SNotificationList.h"

namespace
{
// Anyone who can reach the address can start a sign-in and press the button: at most 3 notifications a minute.
bool TakeNotificationSlot()
{
	static FCriticalSection Mutex;
	static TArray<double> Shown;
	const double Now = FPlatformTime::Seconds();
	FScopeLock Lock(&Mutex);
	Shown.RemoveAll([Now](double At) { return At + 60.0 < Now; });
	if (Shown.Num() >= 3)
	{
		return false;
	}
	Shown.Add(Now);
	return true;
}
}

namespace McpRemoteEndpoints
{
void AskOwnerInEditor(const FMcpRemotePending& Pending)
{
	if (!TakeNotificationSlot())
	{
		UE_LOG(LogMcpRemoteAccess, Warning, TEXT("Remote access: sign-in for %s (code %s) waits; too many approval requests ")
			TEXT("this minute to show it"), *Pending.ClientName, *Pending.PairCode);
		return;
	}
	UE_LOG(LogMcpRemoteAccess, Log, TEXT("Remote access: %s asks to connect (code %s, scopes %s)"), *Pending.ClientName,
		*Pending.PairCode, *FString::Join(Pending.Choice.Scopes, TEXT(", ")));
	const FString Id = Pending.Id;
	const FMcpRemoteChoice Choice = Pending.Choice;
	const FString Text = FString::Printf(TEXT("%s wants to use this editor (%s%s).\nCode %s: approve only if your browser shows ")
		TEXT("the same code."), *Pending.ClientName, *FString::Join(Pending.Choice.Scopes, TEXT(", ")),
		Pending.Choice.Paths.Num() > 0 ? *(TEXT(" in ") + FString::Join(Pending.Choice.Paths, TEXT(", "))) : TEXT(""),
		*Pending.PairCode);
	AsyncTask(ENamedThreads::GameThread, [Id, Choice, Text]()
	{
		if (!FSlateApplication::IsInitialized())
		{
			return;
		}
		const TSharedRef<TWeakPtr<SNotificationItem>> Item = MakeShared<TWeakPtr<SNotificationItem>>();
		const auto Answer = [Id, Choice, Item](bool bApprove)
		{
			const bool bDone = bApprove ? McpRemoteStore::Approve(Id, TEXT("editor"), Choice)
				: McpRemoteStore::EditPending(Id, [](FMcpRemotePending& Live)
					{
						Live.Status = Live.Status == FMcpRemotePending::EState::Approved ? Live.Status
							: FMcpRemotePending::EState::Denied;
					});
			if (const TSharedPtr<SNotificationItem> Shown = Item->Pin())
			{
				Shown->SetText(FText::FromString(bDone ? (bApprove ? TEXT("Approved: the app is connecting.")
					: TEXT("Denied.")) : TEXT("This sign-in already ended.")));
				Shown->SetCompletionState(bApprove && bDone ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
				Shown->ExpireAndFadeout();
			}
		};
		FNotificationInfo Info(FText::FromString(Text));
		Info.bFireAndForget = false;
		Info.ExpireDuration = 600.0f;
		Info.ButtonDetails.Add(FNotificationButtonInfo(FText::FromString(TEXT("Approve")), FText::GetEmpty(),
			FSimpleDelegate::CreateLambda([Answer]() { Answer(true); }), SNotificationItem::CS_Pending));
		Info.ButtonDetails.Add(FNotificationButtonInfo(FText::FromString(TEXT("Deny")), FText::GetEmpty(),
			FSimpleDelegate::CreateLambda([Answer]() { Answer(false); }), SNotificationItem::CS_Pending));
		*Item = FSlateNotificationManager::Get().AddNotification(Info);
		if (const TSharedPtr<SNotificationItem> Shown = Item->Pin())
		{
			Shown->SetCompletionState(SNotificationItem::CS_Pending);
		}
	});
}
}
