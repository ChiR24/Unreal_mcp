#include "Foundation/McpScopedEditorTransaction.h"
#include "Foundation/McpOwnTransaction.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

#include "HAL/CriticalSection.h"
#include "UObject/Package.h"

#include "Editor.h"
#include "Editor/Transactor.h"
#include "ScopedTransaction.h"
#include "UObject/ObjectSaveContext.h"

DEFINE_LOG_CATEGORY_STATIC(LogMcpScopedTransaction, Log, All);

FMcpOwnTransaction::FHanded& FMcpOwnTransaction::Handed()
{
	static FHanded State;
	return State;
}

namespace McpDurableWrites
{
namespace
{
FCriticalSection GWitnessMutex;
uint64 GWriteCount = 0;
FString GLastPackageName;
bool GBound = false;

void OnPackageSaved(const FString& PackageFilename, UPackage* Package, FObjectPostSaveContext Context)
{
	(void)Context;
	RecordDurableWrite(Package ? Package->GetName() : PackageFilename);
}
} // namespace

void EnsureWitnessBound()
{
	FScopeLock Lock(&GWitnessMutex);
	if (GBound)
	{
		return;
	}
	GBound = true;
	// Static handler on purpose: a raw `this` would dangle if editor shutdown
	// destroyed the witness before the delegate was broadcast.
	UPackage::PackageSavedWithContextEvent.AddStatic(&OnPackageSaved);
}

void RecordDurableWrite(const FString& PackageName)
{
	FScopeLock Lock(&GWitnessMutex);
	++GWriteCount;
	GLastPackageName = PackageName;
}

uint64 GetWriteCount()
{
	FScopeLock Lock(&GWitnessMutex);
	return GWriteCount;
}

FString GetLastPackageName()
{
	FScopeLock Lock(&GWitnessMutex);
	return GLastPackageName;
}
} // namespace McpDurableWrites

namespace
{
const TCHAR* const BrokenByWriteCode = TEXT("UNDO_BROKEN_BY_DURABLE_WRITE");

bool ClassifyDurability(EMcpMutationDurability Durability, FString& OutCode, FString& OutDetail)
{
	switch (Durability)
	{
	case EMcpMutationDurability::EditorStateOnly:
		return true;
	case EMcpMutationDurability::DurablePackageWrite:
		OutCode = TEXT("UNDO_UNAVAILABLE_DURABLE_WRITE");
		OutDetail = TEXT("This operation writes a package to disk. Editor undo restores the "
						 "in-memory object, never the bytes already written, so no transaction is "
						 "opened. Reverse it with an explicit compensating call.");
		return false;
	case EMcpMutationDurability::ExternalProcess:
		OutCode = TEXT("UNDO_UNAVAILABLE_EXTERNAL_PROCESS");
		OutDetail = TEXT("This operation hands work to an out-of-process tool (build, cook or "
						 "compile). Its effects live outside the editor transaction buffer, so no "
						 "transaction is opened.");
		return false;
	case EMcpMutationDurability::AsyncPipeline:
		OutCode = TEXT("UNDO_UNAVAILABLE_ASYNC_PIPELINE");
		OutDetail = TEXT("This operation queues work that outlives the request (render or async "
						 "job). It is still running when the scope closes, so no transaction is "
						 "opened.");
		return false;
	}
	OutCode = TEXT("UNDO_UNAVAILABLE_DURABLE_WRITE");
	OutDetail = TEXT("Unclassified durability; refusing to claim undo.");
	return false;
}
} // namespace

FMcpScopedEditorTransaction::FMcpScopedEditorTransaction(
	const FText& InTitle,
	EMcpMutationDurability InDurability,
	const TArray<UObject*>& InObjects)
	: Title(InTitle)
	, Durability(InDurability)
	, OpenState(EMcpTransactionState::RefusedNotUndoable)
	, DurableWritesAtOpen(0)
{
	McpDurableWrites::EnsureWitnessBound();
	DurableWritesAtOpen = McpDurableWrites::GetWriteCount();

	if (!ClassifyDurability(Durability, OpenCode, OpenDetail))
	{
		return;
	}

	if (!GEditor || !GEditor->Trans)
	{
		OpenState = EMcpTransactionState::RefusedNoTransactionBuffer;
		OpenCode = TEXT("UNDO_UNAVAILABLE_NO_TRANSACTION_BUFFER");
		OpenDetail = TEXT("No editor transaction buffer exists, so a transaction would record "
						  "nothing and undo could not restore this mutation.");
		return;
	}

	for (UObject* Object : InObjects)
	{
		// An asset editor makes the asset it opens transactional (FEditableSkeleton does it for a skeleton). An asset
		// created without the flag, as EngineWire's own creates were, refused undo on every later edit.
		if (Object && Object->IsAsset())
		{
			Object->SetFlags(RF_Transactional);
		}
		// While Play runs the actor calls take the playing copy: whoever meant the level reads here that it was not changed.
		const bool bPlaying = McpHandlerUtils::IsOfRunningGame(Object);
		if (bPlaying || !Object || !Object->HasAnyFlags(RF_Transactional))
		{
			OpenState = EMcpTransactionState::RefusedNonTransactionalObject;
			OpenCode = bPlaying ? TEXT("UNDO_UNAVAILABLE_PLAYING_COPY") : TEXT("UNDO_UNAVAILABLE_NON_TRANSACTIONAL_OBJECT");
			const FString Name = Object ? Object->GetName() : FString(TEXT("<null>"));
			OpenDetail = bPlaying ? FString::Printf(TEXT("'%s' belongs to the running game: the change is gone when Play ends. Sent with options.afterPlay "
					 "true it changes the level instead, once Play has ended."), *Name)
				: FString::Printf(TEXT("'%s' does not carry RF_Transactional, so Modify() cannot reach the undo "
					 "buffer and a transaction here would be empty."), *Name);
			return;
		}
	}

	bOutermost = !GEditor->IsTransactionActive();
	Transaction = MakeUnique<FScopedTransaction>(Title);
	for (UObject* Object : InObjects)
	{
		// Modify() returns whether the object actually reached the transaction
		// buffer, so a false here means undo could not restore it. Cancel rather
		// than leave a transaction open that records only part of the change --
		// safe precisely because this runs before the caller mutates anything.
		if (!Object->Modify())
		{
			CancelScope();
			OpenState = EMcpTransactionState::RefusedNonTransactionalObject;
			OpenCode = TEXT("UNDO_UNAVAILABLE_NON_TRANSACTIONAL_OBJECT");
			OpenDetail = FString::Printf(
				TEXT("'%s' did not reach the undo buffer, so undo could not restore it."),
				*Object->GetName());
			return;
		}
	}

	OpenState = EMcpTransactionState::Recording;
	OpenCode.Reset();
	OpenDetail.Reset();
}

FMcpScopedEditorTransaction::~FMcpScopedEditorTransaction()
{
	if (GetState() == EMcpTransactionState::BrokenByDurableWrite)
	{
		// Not a warning: every reply quotes those, and its undo block says it already (one that saves on purpose, as a
		// compiler of a level and its asset does, writes the block before the save).
		UE_LOG(LogMcpScopedTransaction, Log,
			TEXT("Transaction '%s' was opened as undoable but '%s' was written to disk inside its "
				 "scope; undo restores the object and not the file."),
			*Title.ToString(), *McpDurableWrites::GetLastPackageName());
	}
}

bool FMcpScopedEditorTransaction::IsRecordingUndo() const
{
	return GetState() == EMcpTransactionState::Recording;
}

EMcpTransactionState FMcpScopedEditorTransaction::GetState() const
{
	if (OpenState == EMcpTransactionState::Recording &&
		McpDurableWrites::GetWriteCount() != DurableWritesAtOpen)
	{
		return EMcpTransactionState::BrokenByDurableWrite;
	}
	return OpenState;
}

FString FMcpScopedEditorTransaction::GetRefusalCode() const
{
	const EMcpTransactionState State = GetState();
	if (State == EMcpTransactionState::Recording)
	{
		return FString();
	}
	return State == EMcpTransactionState::BrokenByDurableWrite
		? FString(BrokenByWriteCode)
		: OpenCode;
}

FString FMcpScopedEditorTransaction::GetRefusalDetail() const
{
	const EMcpTransactionState State = GetState();
	if (State == EMcpTransactionState::Recording)
	{
		return FString();
	}
	if (State == EMcpTransactionState::BrokenByDurableWrite)
	{
		return FString::Printf(
			TEXT("'%s' was written to disk inside this scope. Editor undo restores the in-memory "
				 "object only; the file keeps the change."),
			*McpDurableWrites::GetLastPackageName());
	}
	return OpenDetail;
}

void FMcpScopedEditorTransaction::DescribeInto(const TSharedPtr<FJsonObject>& Result) const
{
	if (!Result.IsValid())
	{
		return;
	}

	const bool bUndoable = IsRecordingUndo();
	const TSharedPtr<FJsonObject> Undo = MakeShared<FJsonObject>();
	Undo->SetBoolField(TEXT("undoable"), bUndoable);
	if (bUndoable)
	{
		Undo->SetStringField(TEXT("transactionScope"), Title.ToString());
	}
	else
	{
		Undo->SetStringField(TEXT("reasonCode"), GetRefusalCode());
		Undo->SetStringField(TEXT("reason"), GetRefusalDetail());
	}
	Result->SetObjectField(TEXT("undo"), Undo);
}

void FMcpScopedEditorTransaction::CancelScope()
{
	// The engine cannot cancel part of a transaction: cancelling this one inside another's (a batch's, a step handed over
	// for the call) dropped the whole of that one, the changes before it included, with no undo for them. Nested, it only
	// closes: it recorded nothing that changed.
	if (bOutermost) Transaction->Cancel();
	Transaction.Reset();
}

void FMcpScopedEditorTransaction::Cancel()
{
	if (!Transaction) return;
	CancelScope();
	OpenState = EMcpTransactionState::RefusedNotUndoable;
	OpenCode = TEXT("UNDO_CANCELLED");
	OpenDetail = TEXT("The call was refused and changed nothing, so it left no undo step.");
}

void FMcpScopedEditorTransaction::TakeBack()
{
	if (!Transaction)
	{
		return;
	}
	// Known by its id, not its title: one that recorded nothing is dropped as it closes, and the step then on top may be an
	// earlier call's of the same title.
	const FGuid Own = bOutermost && GUndo ? GUndo->GetContext().TransactionId : FGuid();
	Transaction.Reset();
	OpenState = EMcpTransactionState::RefusedNotUndoable;
	OpenCode = TEXT("UNDO_TAKEN_BACK");
	OpenDetail = TEXT("The call was refused and what it had written was undone, so it left nothing to undo.");
	const int32 Last = Own.IsValid() && GEditor && GEditor->Trans ? GEditor->Trans->GetQueueLength() - 1 : -1;
	const FTransaction* Top = Last >= 0 ? GEditor->Trans->GetTransaction(Last) : nullptr;
	if (Top && GEditor->Trans->GetUndoCount() == 0 && Top->GetContext().TransactionId == Own)
	{
		GEditor->UndoTransaction(false);
	}
}

FMcpAssetEdit::FMcpAssetEdit(const TCHAR* InTitle, const TArray<UObject*>& Objects, const TSharedPtr<FJsonObject>& InResponse)
	: Transaction(FText::FromString(InTitle), EMcpMutationDurability::EditorStateOnly, Objects), Response(InResponse)
{
	for (UObject* Object : Objects)
	{
		Object->Modify();
	}
}
