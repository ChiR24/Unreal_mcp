#pragma once

#include "CoreMinimal.h"
#include "Core/Journal/McpChangeJournal.h"
#include "Safety/McpSafeOperationsRenderGuard.h"
#include "UObject/Package.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace McpDelayedExit
{
// What the caller of an editor restart or close agreed to lose (the unsaved packages it was shown), checked again when
// the delay is over (McpEditorRestart.cpp).
struct FApproval
{
  TSet<TWeakObjectPtr<UPackage>> Packages;
  uint64 Revision = McpChangeJournal::LatestSeq();
  TSharedRef<bool> Edited = MakeShared<bool>(false);
  FDelegateHandle Watch() const {
    return UPackage::PackageMarkedDirtyEvent.AddLambda([Flag = Edited, Approved = Packages](UPackage* Package, bool) {
      if (Approved.Contains(Package)) *Flag = true;
    });
  }
  bool Current(const TArray<UPackage*>& Dirty) const {
    if (*Edited || McpMovieRenderRunning() || Revision != McpChangeJournal::LatestSeq()) return false;
    for (UPackage* Package : Dirty) if (!Package || !Packages.Contains(Package)) return false;
    return true;
  }
};
}
