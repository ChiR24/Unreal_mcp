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

private:
	static const FTransaction* TopStep()
	{
		const int32 Last = GEditor->Trans->GetQueueLength() - 1;
		return Last >= 0 ? GEditor->Trans->GetTransaction(Last) : nullptr;
	}

	FText Title;
	bool bOutermost;
	const FTransaction* Before;
	TUniquePtr<FScopedTransaction> Scope;
};
