// Copyright (c) 2025 EngineWire Contributors
// Whether this editor can prove a juice bundle: Niagara runs no system where the editor does not render (McpJuice.h).
#include "Domains/Effect/Juice/McpJuice.h"

#include "Misc/App.h"

namespace McpJuice {
bool CanProveHere(const FSpec &Spec, FString &OutWhy) {
  if (FApp::CanEverRender()) {
    return true;
  }
  for (const FEvent &E : Spec.Events) {
    if ((!E.Burst.IsEmpty() || E.bAuthorBurst) && E.BurstSize > 0) {
      OutWhy = FString::Printf(TEXT("This editor does not render (-nullrhi), and Niagara runs no system there, so %s's burst cannot be seen to prove it. "
                                    "Run with rendering, or give every event burst none."),
                               *E.Name);
      return false;
    }
  }
  return true;
}
} // namespace McpJuice
