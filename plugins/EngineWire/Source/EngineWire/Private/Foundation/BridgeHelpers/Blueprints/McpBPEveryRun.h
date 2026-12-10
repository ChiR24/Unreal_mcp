#pragma once

#include "CoreMinimal.h"

class UEdGraphNode;

// What runs every time an event runs, for the checks that say a node runs "every frame" (lint tick_heavy, the
// networking audit's Tick rules, the timer restarted from Tick). Exec wires are followed as the Blueprint VM takes them:
// past a node with one way out; past every exit of a Sequence, and a loop's Completed, which all run; past a node that
// takes one of several ways out (a Branch, a Switch, an impure cast, Is Valid, Flip Flop) only to what every one of its
// ways leads to, as where a Branch's two ends meet again. A wait (a latent call such as Delay, a timeline, an async
// task) runs the rest on a later frame, and Do Once, Gate, Do N, a Multi Gate, a project macro or a Switch without a
// Default exit (unless it switches on an enum, which has a case for each value) may run none of it.

/** Whether Node is an event the engine runs every frame: an actor's or a component's Tick, a widget's Tick, an
 * animation Blueprint's Update Animation. */
bool McpIsEveryFrameEvent(const UEdGraphNode* Node);

/** The nodes that run every time Event runs, Event included. A loop wired back to a node already running adds nothing:
 * what is sure past it is not followed. */
TSet<const UEdGraphNode*> McpRunsEveryTime(const UEdGraphNode* Event);

/** McpRunsEveryTime, and the pure nodes those read (a pure node runs again for each node that reads it), a pure node
 * read on every way of a Branch included. */
TSet<const UEdGraphNode*> McpRunsEveryTimeWithReads(const UEdGraphNode* Event);

/** What may run when Event runs, Event included, and the pure nodes those read: every way out of every node is
 * followed (both ways of a Branch, every case, a loop's body, Do Once and Gate), except out of a wait (a latent call, a
 * timeline, an async task), whose exits run on a later frame. A replicated variable read there is read on the frames
 * that reach it. */
TSet<const UEdGraphNode*> McpMayRunWithReads(const UEdGraphNode* Event);
