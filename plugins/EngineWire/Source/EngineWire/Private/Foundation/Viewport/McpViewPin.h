#pragma once

#include "CoreMinimal.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "Engine/World.h"

// A level viewport client that latent work keeps across ticks (a path-traced shot, a frame budget fit), with the world
// it showed when the work was judged for its caller. The work runs on the core ticker, where no caller is set and the
// held getters judge nothing, so it goes on only while the client still shows that world: a level loaded meanwhile
// (another team's, perhaps) ends it instead of being drawn, measured or read for this caller.
struct FMcpViewPin
{
	FEditorViewportClient* Client = nullptr;
	TWeakObjectPtr<UWorld> World;

	FMcpViewPin() = default;
	explicit FMcpViewPin(FEditorViewportClient* InClient) : Client(InClient), World(InClient ? InClient->GetWorld() : nullptr) {}

	// The editor still lists the client (a layout change can close it), so what the work changed on it may be put back.
	bool Open() const { return Client && GEditor && GEditor->GetAllViewportClients().Contains(Client); }

	// Open, and still showing the world judged at the start.
	bool Still() const { return Open() && World.IsValid() && Client->GetWorld() == World.Get(); }
};

class FJsonObject;
namespace McpViewBefore
{
// With restoreView in Payload: where the level viewport's camera stands is noted, before Holder's call moves it.
void Take(const FString& Holder, const TSharedPtr<FJsonObject>& Payload);
// Holder has answered. The camera goes back once the last of those that asked for it has: two calls that wait for their
// pictures at once find the view as the first of them did.
void GiveBack(const FString& Holder);
} // namespace McpViewBefore
