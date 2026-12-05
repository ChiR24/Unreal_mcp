// The intent families (see the header).

#include "MCP/Gateway/Search/McpSearchIntentFamilies.h"

namespace
{
const FMcpIntentFamily GIntentFamilies[] = {
	{TEXT("world.query"), TEXT("Read the level, its actors, components and properties, the editor view, logs and profiles: what is there now.")},
	{TEXT("world.compile"), TEXT("Build and change the level: spawn, place and arrange actors, landscapes, foliage, water, splines, PCG, sublevels and streaming.")},
	{TEXT("asset.compile"), TEXT("Create, import, organize and edit assets in the content browser: meshes, textures, data tables, enums, structs, USD.")},
	{TEXT("rig.compile"), TEXT("Skeletons, skinning, sockets, animation assets, animation Blueprints, Control Rig, retargeting, characters and MetaHumans.")},
	{TEXT("sim.compile"), TEXT("Physics simulation: ragdolls, physics assets and materials, vehicles, cloth, forces and settling.")},
	{TEXT("render.compile"), TEXT("How things look: materials, Niagara effects, sequences and cinematics, render and display settings, frame budgets.")},
	{TEXT("audio.compile"), TEXT("Sounds, sound cues, MetaSounds, attenuation, mixes and acoustics.")},
	{TEXT("logic.compile"), TEXT("Game logic: Blueprints and their graphs, widgets and UI, AI, abilities, combat, inventory, interaction, networking, input, C++ classes, builds and packaging.")},
	{TEXT("verify.prove"), TEXT("Prove a result holds: audits, verifiers, lint, playtests and Play-in-Editor runs, each answering pass or what fails and how to fix it.")},
	{TEXT("patch.apply"), TEXT("Apply a change in one checked call: run_script, saved recipes, a property write answered as a diff, console commands, reflected calls.")},
	{TEXT("job.poll"), TEXT("Long operations running as tasks: their status, their result, and cancelling them.")},
	{TEXT("session.commit"), TEXT("Commit and manage the session: save, undo, snapshots, source control, project settings, plugins, budgets and which tools are on.")},
};
}

TConstArrayView<FMcpIntentFamily> McpIntentFamilies()
{
	return MakeArrayView(GIntentFamilies);
}

const FMcpIntentFamily* McpFindIntentFamily(const FString& Id)
{
	for (const FMcpIntentFamily& Family : GIntentFamilies)
	{
		if (Id.Equals(Family.Id, ESearchCase::CaseSensitive)) return &Family;
	}
	return nullptr;
}
