// McpPromptCatalog.cpp
// The six step-by-step workflow prompts, data only; the playbooks follow them (McpPromptPlaybooks.cpp).
#include "MCP/Primitives/McpPromptCatalog.h"

const TArray<FMcpWorkflowPrompt>& McpWorkflowPrompts()
{
	static const TArray<FMcpWorkflowPrompt> Prompts = [] {
	TArray<FMcpWorkflowPrompt> All = {
		FMcpWorkflowPrompt{ TEXT("inspect-fix"), TEXT("Inspect and fix an object property"),
			TEXT("Walk through inspecting a UObject and correcting a single property, one reviewed call at a time."),
			{ {TEXT("objectPath"), true, TEXT("Content path of the object to inspect")},
			  {TEXT("propertyName"), false, TEXT("Name of the property to review")},
			  {TEXT("newValue"), false, TEXT("Value you intend to set, for your reference")} },
			{ {TEXT("Read the current editor selection to confirm the target."), TEXT("inspect.get_selected_actors"), TEXT("inspect"), TEXT("get_selected_actors"), TEXT(""), TEXT("Confirm the selected actor is the intended target before reading or changing anything.")},
			  {TEXT("Introspect the object and its components."), TEXT("inspect.inspect_object"), TEXT("inspect"), TEXT("inspect_object"), TEXT(""), TEXT("Inspection is read-only; use it to understand the object before any edit.")},
			  {TEXT("Read the specific property you plan to change."), TEXT("inspect.get_property"), TEXT("inspect"), TEXT("get_property"), TEXT(""), TEXT("Note the current value so you can revert the change by hand if needed.")},
			  {TEXT("Apply the fix to a single property."), TEXT("inspect.set_property"), TEXT("inspect"), TEXT("set_property"), TEXT(""), TEXT("Review the new value; this edits editor state only when you run the call yourself.")} } },
		FMcpWorkflowPrompt{ TEXT("asset-import"), TEXT("Import an asset into the project"),
			TEXT("Check the destination, import from a source you supply, then validate the result."),
			{ {TEXT("destinationPath"), true, TEXT("Content folder to import into")},
			  {TEXT("sourceFormat"), false, TEXT("Source file format"), {TEXT("fbx"), TEXT("obj"), TEXT("gltf"), TEXT("png"), TEXT("wav")}} },
			{ {TEXT("List the destination folder contents."), TEXT("asset.list"), TEXT("manage_asset"), TEXT("list"), TEXT("ue://project"), TEXT("Confirm the destination path is correct so you do not overwrite existing assets.")},
			  {TEXT("Check whether the target asset already exists."), TEXT("asset.exists"), TEXT("manage_asset"), TEXT("exists"), TEXT(""), TEXT("If it already exists, decide whether replacing it is intended before importing.")},
			  {TEXT("Import the asset from your chosen source."), TEXT("asset.import"), TEXT("manage_asset"), TEXT("import"), TEXT(""), TEXT("Use a sourcePath inside the project or upload base64 sourceData with fileName. Setting overwrite to true requires explicit consent.")},
			  {TEXT("Validate the imported asset."), TEXT("asset.validate"), TEXT("manage_asset"), TEXT("validate"), TEXT(""), TEXT("Review the validation report before using the asset in a level.")} } },
		FMcpWorkflowPrompt{ TEXT("level-build"), TEXT("Create and build a level"),
			TEXT("Create a working level, build its lighting, and save it, reviewing each step."),
			{ {TEXT("levelPath"), true, TEXT("Content path for the level")} },
			{ {TEXT("Read the current level."), TEXT("manage_level.get_current_level"), TEXT("manage_level"), TEXT("get_current_level"), TEXT(""), TEXT("Confirm which level is active before creating or building anything.")},
			  {TEXT("Create the working level."), TEXT("manage_level.create_level"), TEXT("manage_level"), TEXT("create_level"), TEXT(""), TEXT("Check for unsaved work first. Supply levelName and its levelPath folder. This saves and opens a new map, or opens an existing map without replacing it.")},
			  {TEXT("Build lighting for the level."), TEXT("build_environment.build_lighting"), TEXT("build_environment"), TEXT("build_lighting"), TEXT(""), TEXT("Lighting builds can be slow; start the build yourself when the scene is ready.")},
			  {TEXT("Save the level."), TEXT("manage_level.save"), TEXT("manage_level"), TEXT("save"), TEXT(""), TEXT("Saving routes through the safe save wrapper; review the scene before you save.")} } },
		FMcpWorkflowPrompt{ TEXT("blueprint-edit"), TEXT("Edit a Blueprint"),
			TEXT("Read a Blueprint, add a variable and an SCS component, then compile it."),
			{ {TEXT("blueprintPath"), true, TEXT("Content path of the Blueprint")},
			  {TEXT("variableName"), false, TEXT("Name of a variable to add")} },
			{ {TEXT("Read the Blueprint definition."), TEXT("blueprint.get_blueprint"), TEXT("manage_blueprint"), TEXT("get_blueprint"), TEXT(""), TEXT("Understand the current Blueprint before editing it.")},
			  {TEXT("Add a variable to the Blueprint."), TEXT("blueprint.add_variable"), TEXT("manage_blueprint"), TEXT("add_variable"), TEXT(""), TEXT("Pick a clear variable name; the change applies only when you run the call.")},
			  {TEXT("Add a component through the SCS."), TEXT("blueprint.add_scs_component"), TEXT("manage_blueprint"), TEXT("add_scs_component"), TEXT(""), TEXT("Components are owned by the Simple Construction Script; review the component setup.")},
			  {TEXT("Compile the Blueprint."), TEXT("blueprint.compile"), TEXT("manage_blueprint"), TEXT("compile"), TEXT(""), TEXT("Compile to surface errors; read the compile result yourself before using the Blueprint.")} } },
		FMcpWorkflowPrompt{ TEXT("validation"), TEXT("Validate assets and check that a level exists"),
			TEXT("Validate project assets, inspect a specific asset and check that a level exists."),
			{ {TEXT("assetPath"), false, TEXT("Content path of an asset to focus on")} },
			{ {TEXT("Read the project context."), TEXT("inspect.get_project_settings"), TEXT("inspect"), TEXT("get_project_settings"), TEXT("ue://project"), TEXT("Confirm the project and engine version before running validation.")},
			  {TEXT("Check the project assets with dataValidation enabled."), TEXT("system_control.validate_assets"), TEXT("system_control"), TEXT("validate_assets"), TEXT("ue://capability/catalog"), TEXT("Validation is read-only; review each reported issue yourself.")},
			  {TEXT("Validate a specific asset."), TEXT("asset.validate"), TEXT("manage_asset"), TEXT("validate"), TEXT(""), TEXT("Use this to focus on one asset flagged by the project scan.")},
			  {TEXT("Check that the level asset exists at levelPath."), TEXT("manage_level.validate_level"), TEXT("manage_level"), TEXT("validate_level"), TEXT(""), TEXT("This checks package and file existence, not the contents of the map.")} } },
		FMcpWorkflowPrompt{ TEXT("sequence-render"), TEXT("Render a level sequence"),
			TEXT("Prepare and run a Movie Render Queue job for a level sequence, reviewing each step."),
			{ {TEXT("sequencePath"), true, TEXT("Content path of the level sequence")},
			  {TEXT("outputFormat"), false, TEXT("Render output format"), {TEXT("png"), TEXT("jpg"), TEXT("bmp"), TEXT("exr"), TEXT("video")}} },
			{ {TEXT("Read the sequence properties."), TEXT("sequence.get_properties"), TEXT("manage_sequence"), TEXT("get_properties"), TEXT("ue://project"), TEXT("Confirm the sequence, frame range, and resolution before rendering.")},
			  {TEXT("Create a Movie Render Queue job."), TEXT("sequence.mrq.create_render_job"), TEXT("manage_sequence"), TEXT("create_render_job"), TEXT(""), TEXT("Creating a job does not render; it only prepares the queue entry.")},
			  {TEXT("Configure the render output settings."), TEXT("sequence.mrq.configure_output_settings"), TEXT("manage_sequence"), TEXT("configure_output_settings"), TEXT(""), TEXT("Confirm the output directory and format yourself before rendering.")},
			  {TEXT("Queue the render job."), TEXT("sequence.mrq.queue_render"), TEXT("manage_sequence"), TEXT("queue_render"), TEXT(""), TEXT("Queuing enables the job; it does not start rendering.")},
			  {TEXT("Start the render."), TEXT("sequence.mrq.start_render"), TEXT("manage_sequence"), TEXT("start_render"), TEXT(""), TEXT("Rendering can be long-running and writes files; you start it explicitly.")} } },
	};
	All.Append(McpPlaybookPrompts());
	return All;
	}();
	return Prompts;
}
