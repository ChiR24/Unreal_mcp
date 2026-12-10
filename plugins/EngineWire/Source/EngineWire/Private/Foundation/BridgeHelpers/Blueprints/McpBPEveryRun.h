#pragma once

#include "CoreMinimal.h"

class UEdGraphNode;
class UEdGraphPin;

// What runs every time an event runs, for the checks that say a node runs "every frame" (lint tick_heavy, the
// networking audit's Tick rules, the timer restarted from Tick). Exec wires are followed as the Blueprint VM takes them:
// past a node with one way out; past every exit of a Sequence, and a loop's Completed, which all run; past a node that
// takes one of several ways out (a Branch, a Switch, an impure cast, Is Valid, Flip Flop) only to what every one of its
// ways leads to, as where a Branch's two ends meet again. A wait runs the rest on a later frame: what leaves a latent
// call such as Delay or a timeline, and an async task's delegate exits (Completed, On Success); an async task's then
// runs at once, every time. Do Once, Gate, Do N, a Multi Gate, a project macro or a Switch without a Default exit
// (unless it switches on an enum, which has a case for each value) may run none of it.

/** Whether leaving Node through its exec output Out runs on a later frame: every exit of a latent call (Delay) or a
 * timeline, and every exit of an async task (Async Save Game to Slot, AI Move To) but then, which the engine runs right
 * after starting the task, or when it could not start. */
bool McpWaitsThrough(const UEdGraphNode* Node, const UEdGraphPin* Out);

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
 * followed (both ways of a Branch, every case, a loop's body, Do Once and Gate, an async task's then), except the
 * exits that wait (McpWaitsThrough), which run on a later frame. A replicated variable read there is read on the frames
 * that reach it. */
TSet<const UEdGraphNode*> McpMayRunWithReads(const UEdGraphNode* Event);
