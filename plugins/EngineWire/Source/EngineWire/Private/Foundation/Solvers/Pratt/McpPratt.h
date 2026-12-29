// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

// A Pratt parser for the assertions a call states about the editor (execute's options.expect and options.require):
//   Lamp on Table, "Point Light 2" inside Room, Chair facing Table, Lamp near Table within 50,
//   Cube.location.z in 0..10, Lamp.LightComponent.Intensity > 1000, Door exists, /Game/BP_Door compiles,
//   noWarnings, not Lamp hidden, A on B and C on D, (A on B or A on C), HeroCam looksLike Lobby_Day within 0.05,
//   logged "Door opened", logged "TOTAL=179" == 1, inPlay Crate.location.z < 100 (judged in the running game only),
//   editor.level == L_Main, editor.unsavedAssets == 0 (the editor itself).
// A comparison's sides and a range's ends are terms: + - * / over numbers, reads (S.Ammo), the Play clock t (seconds of
// Play, in a Play test only) and abs floor ceil round min max: S.Ammo == S.Magazine - 1, S.Frame in t * 60 - 3 .. t * 60.
// A Play test judges a window over time: at 1.5: A (the first sample from 1.5 s), during 1..3: A (every sample in it),
// eventually 1..2: A (some sample in it); a window, like inPlay and not, takes the one clause after it.
// Names hold letters, digits, _ - and / (an asset path); quotes hold anything else. Keywords match in any case. A name
// may hold - and /, so subtraction and division take spaces round the sign.
// Precedence, loosest first: or, and, not, inPlay and the windows, then a relation, comparison or predicate.
namespace McpPratt
{
/** One node: an operator over its operands, or a leaf (Op empty): a name or dotted path (Path, one segment per part), or
 *  a number. */
struct FNode
{
    FString Op;
    TArray<FString> Path;
    double Number = 0.0;
    bool bNumber = false;
    TArray<TSharedPtr<FNode>> Args;
};

/** Parses Source; false with OutError naming what was expected and the character it stopped at. */
bool Parse(const FString& Source, TSharedPtr<FNode>& OutRoot, FString& OutError);

/** The node written back as text, fully parenthesized (for tests and replies). */
FString Print(const TSharedPtr<FNode>& Node);
} // namespace McpPratt
