// The owner's approval of a sign-in in the editor: a notification that shows the sign-in's code, so the owner approves
// the one they started in their browser and not one a stranger started at the same time.
#include "MCP/RemoteAccess/OAuth/McpRemoteEndpoints.h"

#include "Async/Async.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "Misc/ScopeLock.h"
#include "UI/McpOwnerOnly.h"
#include "Widgets/Notifications/SNotificationList.h"

namespace
{
// The other way to approve: the capability token where the page takes it, else a connect link (no approval needed).
FString OtherWay()
{
	return McpRemoteEndpoints::TakesOwnerToken() ? TEXT("approve with the capability token")
		: TEXT("make a connect link (Tools > Connect AI Apps, or manage_tools create_connect_link) and add the app with it");
}

// Anyone who can reach the address can start a sign-in and press the button: at most 3 notifications a minute, and one
// a minute for each app, so one app's requests never take all three.
struct FNotificationSlots
{
	FCriticalSection Mutex;
	TArray<TPair<FString, double>> Shown;  // whose app, and when

	static FNotificationSlots& Get()
	{
		static FNotificationSlots Instance;
		return Instance;
	}
};

FString TakeNotificationSlot(const FString& ClientId)
{
	FNotificationSlots& Slots = FNotificationSlots::Get();
	const double Now = FPlatformTime::Seconds();
	FScopeLock Lock(&Slots.Mutex);
	TArray<TPair<FString, double>>& Shown = Slots.Shown;
	Shown.RemoveAll([Now](const TPair<FString, double>& Slot) { return Slot.Value + 60.0 < Now; });
	if (Shown.ContainsByPredicate([&ClientId](const TPair<FString, double>& Slot)
		{ return Slot.Key.Equals(ClientId, ESearchCase::CaseSensitive); }))
	{
		return TEXT("The editor already showed an approval request from this app this minute, so it cannot show this one. ")
			TEXT("Approve that request, try again in a minute, or ") + OtherWay() + TEXT(".");
	}
	if (Shown.Num() >= 3)
	{
		return TEXT("The editor already showed 3 approval requests this minute, so it cannot show this one. Try again in a ")
			TEXT("minute, or ") + OtherWay() + TEXT(".");
	}
	Shown.Add({ ClientId, Now });
	return FString();
}

// What a click that changed nothing says: the sign-in was answered already (in the browser, or on another notification
// for it), has ended, or could not be approved.
FString UnchangedText(const FString& Id)
{
	FMcpRemotePending Live;
	if (!McpRemoteStore::GetPending(Id, Live))
	{
		return TEXT("This sign-in already ended.");
	}
	switch (Live.Status)
	{
	case FMcpRemotePending::EState::Approved:
		return TEXT("This sign-in was already approved: the app is connecting.");
	case FMcpRemotePending::EState::Denied:
		return TEXT("This sign-in was already denied.");
	default:
		return TEXT("The editor could not approve this sign-in. Start it again from the app.");
	}
}
}

namespace McpRemoteEndpoints
{
bool TakeOwnerNotification(const FMcpRemotePending& Pending, FString& OutWhyNot)
{
	if (!FSlateApplication::IsInitialized())
	{
		OutWhyNot = TEXT("This editor runs without a window, so it cannot show a notification. Instead, ") + OtherWay() + TEXT(".");
	}
	else
	{
		OutWhyNot = TakeNotificationSlot(Pending.ClientId);
	}
	if (OutWhyNot.IsEmpty())
	{
		return true;
	}
	UE_LOG(LogMcpRemoteAccess, Warning, TEXT("Remote access: no notification shown for %s's sign-in (code %s): %s"),
		*Pending.ClientName, *Pending.PairCode, *OutWhyNot);
	return false;
}

void GiveBackOwnerNotification(const FMcpRemotePending& Pending)
{
	FNotificationSlots& Slots = FNotificationSlots::Get();
	FScopeLock Lock(&Slots.Mutex);
	// An app holds one at most, so its name is enough to find it.
	Slots.Shown.RemoveAll([&Pending](const TPair<FString, double>& Slot)
		{ return Slot.Key.Equals(Pending.ClientId, ESearchCase::CaseSensitive); });
}

void AskOwnerInEditor(const FMcpRemotePending& Pending)
{
	UE_LOG(LogMcpRemoteAccess, Log, TEXT("Remote access: %s asks to connect (code %s, scopes %s)"), *Pending.ClientName,
		*Pending.PairCode, *FString::Join(Pending.Choice.Scopes, TEXT(", ")));
	const FString Id = Pending.Id;
	const FMcpRemoteChoice Choice = Pending.Choice;
	const FString Text = FString::Printf(TEXT("%s wants to use this editor: %s.\nCode %s: approve only if your browser shows the ")
		TEXT("same code."), *Pending.ClientName, *McpRemoteStore::InWords(Pending.Choice), *Pending.PairCode);
	AsyncTask(ENamedThreads::GameThread, [Id, Choice, Text]()
	{
		if (!FSlateApplication::IsInitialized())
		{
			return;
		}
		const TSharedRef<TWeakPtr<SNotificationItem>> Item = MakeShared<TWeakPtr<SNotificationItem>>();
		const auto Answer = [Id, Choice, Item](bool bApprove)
		{
			// The store changes a sign-in only while it is undecided, so a Deny after an Approve (or the browser's answer)
			// changes nothing and says so.
			const bool bDone = bApprove ? McpRemoteStore::Approve(Id, TEXT("editor"), Choice) : McpRemoteStore::Deny(Id);
			if (const TSharedPtr<SNotificationItem> Shown = Item->Pin())
			{
				Shown->SetText(FText::FromString(!bDone ? UnchangedText(Id)
					: FString(bApprove ? TEXT("Approved: the app is connecting.") : TEXT("Denied."))));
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
			Shown->SetTag(McpOwnerOnly::Tag);
			Shown->SetCompletionState(SNotificationItem::CS_Pending);
		}
	});
}
}
