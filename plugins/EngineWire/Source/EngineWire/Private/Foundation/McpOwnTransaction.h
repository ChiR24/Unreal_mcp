// Copyright (c) 2025 EngineWire Contributors
//
// One undo step a request opens for its writes, and takes back when the request fails after writing, so a refusal
// leaves the level and its assets as they were. Only a step this request opened is undone: inside a caller's open
// transaction (a batch, a recipe) the changes stay part of that one, and a step something else has since recorded over
// is never undone in its place.

#pragma once

#include "CoreMinimal.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "ScopedTransaction.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "UObject/WeakObjectPtr.h"

class FMcpOwnTransaction
{
public:
	explicit FMcpOwnTransaction(const FText& InTitle)
		: Title(InTitle)
		, bOutermost(GEditor && GEditor->Trans && !GEditor->IsTransactionActive())
		, Before(bOutermost ? TopStep() : nullptr)
		, Scope(MakeUnique<FScopedTransaction>(InTitle))
	{
	}

	/** Closes the step and keeps it. */
	void Keep()
	{
		Scope.Reset();
	}

	/** Drops the step from the history, for a call that turned out to change nothing; inside a caller's transaction
	 *  it only closes, since cancelling there would drop the caller's step. */
	void Drop()
	{
		if (Scope && bOutermost)
		{
			Scope->Cancel();
		}
		Scope.Reset();
	}

	/** Closes the step and undoes it; true when the changes were taken back. */
	bool Undo()
	{
		Scope.Reset();
		if (!bOutermost || !GEditor || !GEditor->Trans)
		{
			return false;
		}
		// A new newest step, under this title: an object undo does not track (a running game's) records none, and the
		// newest step is then the user's own, which a title alone did not tell apart from an earlier step of the same kind.
		const FTransaction* Top = TopStep();
		return Top && Top != Before && GEditor->Trans->GetUndoCount() == 0 && Top->GetTitle().EqualTo(Title) && GEditor->UndoTransaction(false);
	}

	/**
	 * A step handed over for a request whose handlers compile and save as they go, so that each need not scope its own
	 * (the widget dispatcher hands one). A Blueprint compile must not run inside an open step: it records the
	 * replacement of the Blueprint's placed actors in it, and undoing such a step took them out of the level. A save is
	 * nothing undo takes back. So the safe wrappers (McpCompileBlueprint, McpSafeAssetSave) hold an FPause across their
	 * work: the step so far ends before it, and the next begins after it with Record run again, so what the handler
	 * changes next is recorded too. A step that recorded no change leaves nothing in the history; a handler that
	 * changes, compiles and changes again leaves two.
	 *
	 * An object a handler makes (RF_Transactional) is recorded as made by the step open at that moment, and undo then
	 * marks it garbage. A step that only made an object counts as no change and is discarded with that record: so a
	 * handler makes an object in the stretch that puts it to use, after whatever it has compiled first.
	 */
	struct FHanded
	{
		TUniquePtr<FMcpOwnTransaction> Step;
		FText Title;
		/** Records what the request may change (Record on each object), run as every step opens. */
		TFunction<void()> Record;
		/** The steps kept so far, oldest first. */
		TArray<FGuid> Kept;
	};

	// One for the editor, kept in the core module (McpScopedEditorTransaction.cpp): the wrappers are inline in every
	// module that saves or compiles, and each would otherwise hold a step of its own.
	ENGINEWIRE_API static FHanded& Handed();

	static bool IsHanded()
	{
		return static_cast<bool>(Handed().Record);
	}

	/** Opens the first step. Not inside another open transaction, nor while a step is handed: check both first. */
	static void Hand(const FText& InTitle, TFunction<void()> InRecord)
	{
		FHanded& State = Handed();
		State.Title = InTitle;
		State.Record = MoveTemp(InRecord);
		State.Kept.Reset();
		OpenHanded();
	}

	/** Ends the open step and the hand-over: called by whoever handed it, when its handler has returned. */
	static void EndHanded()
	{
		CloseHanded();
		Handed().Record = nullptr;
		Handed().Kept.Reset();
	}

	/**
	 * For a handler whose change turned out wrong (a binding that does not compile, a widget that cannot be seated):
	 * the steps handed so far, the open one with them, are undone, newest first, and none can be redone, so the failed
	 * call leaves nothing in the history. False when there is no hand-over or a step is no longer the newest: the
	 * caller then cleans up by hand. bGoOn false ends the hand-over as well, for a caller that puts the rest back itself:
	 * what it does then is recorded nowhere, so it leaves no step whose undo would bring the refused change back.
	 */
	static bool TakeBackHanded(bool bGoOn = true)
	{
		FHanded& State = Handed();
		if (!State.Record || !GEditor || !GEditor->Trans)
		{
			return false;
		}
		CloseHanded();
		bool bAll = true;
		while (bAll && State.Kept.Num() > 0)
		{
			const FTransaction* Top = TopStep();
			bAll = Top && GEditor->Trans->GetUndoCount() == 0 && Top->GetContext().TransactionId == State.Kept.Last() &&
				GEditor->UndoTransaction(false);
			State.Kept.Pop();
		}
		State.Kept.Reset();
		if (bGoOn)
		{
			OpenHanded();
		}
		else
		{
			State.Record = nullptr;
		}
		return bAll;
	}

	/** Records Object in the open step before an edit that may yet be refused, so nothing is marked dirty. Its package goes with it: the
	 *  engine records one only once it was marked inside a step, and ours are marked after the edit. Undone after a save, such an edit
	 *  left the package looking saved while its file still held what was undone. */
	static void Record(UObject* Object)
	{
		if (Object)
		{
			Object->SetFlags(RF_Transactional);
			Object->GetPackage()->SetFlags(RF_Transactional);
			Object->Modify(false);
		}
	}

	/** Records Asset and every object inside it in the open step, before an edit of them; marks nothing dirty. */
	static void RecordAsset(UObject* Asset)
	{
		const auto RecordObject = [](UObject* Object)
		{
			if (!Object->HasAnyFlags(RF_Transient))
			{
				Record(Object);
			}
		};
		if (Asset)
		{
			RecordObject(Asset);
			ForEachObjectWithOuter(Asset, RecordObject); // nested objects too, by its default in every 5.x
		}
	}

	/**
	 * Hands a step over for as long as it lives: what a dispatcher holds while its handler runs. None with an empty
	 * Record (a read, an action that keeps a step of its own), while one is handed already, or inside another's open
	 * transaction, which then holds the changes.
	 */
	struct FHandOver
	{
		FHandOver(const FText& InTitle, TFunction<void()> InRecord)
			: bHanded(InRecord && !IsHanded() && GEditor && !GEditor->IsTransactionActive())
		{
			if (bHanded)
			{
				Hand(InTitle, MoveTemp(InRecord));
			}
		}
		/** For an edit of one asset: records Asset and every object inside it (its nodes, its editor graph). None for null. */
		FHandOver(const FText& InTitle, UObject* Asset)
			: FHandOver(InTitle, Asset ? TFunction<void()>([Subject = TWeakObjectPtr<UObject>(Asset)]() { RecordAsset(Subject.Get()); })
									   : TFunction<void()>())
		{
		}
		~FHandOver()
		{
			if (bHanded)
			{
				EndHanded();
			}
		}
		FHandOver(const FHandOver&) = delete;
		FHandOver& operator=(const FHandOver&) = delete;

	private:
		bool bHanded;
	};

	/** Held by the safe wrappers across a compile or a save. */
	struct FPause
	{
		FPause()
			: bPaused(Handed().Step.IsValid())
		{
			if (bPaused)
			{
				CloseHanded();
			}
		}
		~FPause()
		{
			if (bPaused && Handed().Record)
			{
				OpenHanded();
			}
		}
		FPause(const FPause&) = delete;
		FPause& operator=(const FPause&) = delete;

	private:
		bool bPaused;
	};

private:
	static const FTransaction* TopStep()
	{
		const int32 Last = GEditor->Trans->GetQueueLength() - 1;
		return Last >= 0 ? GEditor->Trans->GetTransaction(Last) : nullptr;
	}

	static void OpenHanded()
	{
		FHanded& State = Handed();
		if (!State.Step) // one at a time: a second would nest in the first and be no step of its own
		{
			State.Step = MakeUnique<FMcpOwnTransaction>(State.Title);
			State.Record();
		}
	}

	/** Ends the open handed step and notes it when the buffer kept it (a step that changed nothing is dropped). */
	static void CloseHanded()
	{
		FHanded& State = Handed();
		if (!State.Step)
		{
			return;
		}
		const FTransaction* Was = State.Step->Before;
		const bool bOwn = State.Step->bOutermost;
		State.Step->Keep();
		State.Step.Reset();
		const FTransaction* Top = bOwn && GEditor && GEditor->Trans ? TopStep() : nullptr;
		if (Top && Top != Was)
		{
			State.Kept.Add(Top->GetContext().TransactionId);
		}
	}

	FText Title;
	bool bOutermost;
	const FTransaction* Before;
	TUniquePtr<FScopedTransaction> Scope;
};
