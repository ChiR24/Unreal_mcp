<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/roadmap-dark.avif">
    <img src="../Public/docs/roadmap.webp" alt="The numbers 1 to 48 stand in rows, a town under construction. The finished ones carry forest, sea, city, sand or snow on their roofs. The others are bare blocks, each as high as its list is ticked, many of them low. 38, 42, 44 and 47 are only chalk outlines on the ground. The key below reads: stands, done. Half built, partly done, as high as its list is ticked. Chalk, planned." width="100%">
  </picture>
</p>

# Roadmap for Unreal Engine MCP Server

Forty-eight areas, each with a list of what it takes to work there. In the picture a number is as high as the share of its list that is ticked. The numbers name areas, not an order.

| Area | Stands | Half built | Chalk |
| --- | --- | --- | --- |
| **Foundation** | [1&nbsp;Architecture](#phase-01) · [2&nbsp;Graphs and logic](#phase-02) · [3&nbsp;Cinematics and visuals](#phase-03) · [4&nbsp;System](#phase-04) · [5&nbsp;Infrastructure](#phase-05) | | |
| **Content** | [6&nbsp;Geometry](#phase-06) · [8&nbsp;Materials](#phase-08) · [9&nbsp;Textures](#phase-09) · [11&nbsp;Audio](#phase-11) | [7&nbsp;Skeletal meshes](#phase-07) · [10&nbsp;Animation](#phase-10) · [12&nbsp;Niagara](#phase-12) | |
| **Gameplay** | [16&nbsp;AI](#phase-16) | [13&nbsp;Abilities](#phase-13) · [14&nbsp;Characters](#phase-14) · [15&nbsp;Combat](#phase-15) · [17&nbsp;Inventory](#phase-17) · [18&nbsp;Interaction](#phase-18) · [35&nbsp;More systems](#phase-35) | |
| **Screens and players** | | [19&nbsp;UI](#phase-19) · [20&nbsp;Networking](#phase-20) · [21&nbsp;Game framework](#phase-21) · [22&nbsp;Sessions](#phase-22) | |
| **World** | [24&nbsp;Volumes](#phase-24) · [25&nbsp;Navigation](#phase-25) · [26&nbsp;Splines](#phase-26) · [27&nbsp;PCG](#phase-27) · [28&nbsp;Environment](#phase-28) | [23&nbsp;Levels](#phase-23) | |
| **Light and film** | [29&nbsp;Lighting](#phase-29) (its live record is pending) · [30&nbsp;Cinematics and media](#phase-30) | | |
| **Production** | | [31&nbsp;Data](#phase-31) · [32&nbsp;Build](#phase-32) · [33&nbsp;Testing](#phase-33) · [34&nbsp;Editor utilities](#phase-34) | |
| **Plugins** | | [36&nbsp;Characters](#phase-36) · [37&nbsp;Assets and content](#phase-37) · [39&nbsp;Motion capture](#phase-39) · [40&nbsp;Virtual production](#phase-40) · [41&nbsp;XR](#phase-41) · [43&nbsp;Online services](#phase-43) · [45&nbsp;Utilities](#phase-45) · [46&nbsp;Physics and destruction](#phase-46) | [38&nbsp;Audio middleware](#phase-38) · [42&nbsp;AI and NPC](#phase-42) · [44&nbsp;Streaming](#phase-44) |
| **For every player** | | [48&nbsp;Modding](#phase-48) | [47&nbsp;Accessibility](#phase-47) |

Also here: [the next deliverable](#choose-the-next-deliverable), [how much there is today](#how-much-there-is-today), [what a checked box means](#what-a-checked-box-means), [statistics](#statistics) and [how to contribute](#contributing).

## Choose the next deliverable

Use the single [Roadmap board](https://github.com/users/ChiR24/projects/3/views/2) for execution order and current workflow. This document keeps the detailed feature scope; the [generated action reference](action-reference.generated.md) defines what is callable. Phase numbers identify areas, not a mandatory implementation sequence.

**Recommended Ready queue — proposals, not assignments or deadlines:**

| Order | Bounded deliverable | Acceptance focus |
|-------|---------------------|------------------|
| 1 | [Phase 33: reproducible validation baseline](#phase-33) | Record the commit, commands and exit codes; distinguish unit/static checks from plugin builds and live Unreal runs. |
| 2 | [Phase 34: editor-toolset authorization](#phase-34) | Demonstrate scope, consent and path restrictions on both transports before expanding generic tool invocation. |
| 3 | [Phase 37: Fab import reliability](#phase-37) | Verify persistence after restart, cancellation, partial failure, changed repeat-add options and relocation references. |
| 4 | [Phase 32: packaging lifecycle](#phase-32) | Verify real outputs, status, cancellation and failed-process receipts on a small owned fixture. |

[Phase 29](#phase-29) separately awaits its lighting/post-process live-acceptance record. Prioritize that validation rather than describing it as universally live-tested.

### Workflow is not coverage

- **Backlog:** unselected work, including phases that already have partial implementation.
- **Ready:** a recommended slice has acceptance criteria and known prerequisites; nobody is presumed to have started it.
- **In Progress:** an owner has actually accepted the work. Aim for no more than two active slices.
- **Needs Validation:** a known acceptance gate remains unsatisfied.
- **Done:** the documented phase scope is implemented, not certified across every supported engine version.

The board's separate **Coverage** field records Implemented, Partial, Planned or Blocked. Finishing one slice does not make a still-partial phase Done: update its remaining scope and choose the next slice. Suggested priorities are recommendations; original estimates and historical notes are retained as history.

### Evidence required for completion

Attach the implementation commit, exact test commands/results, relevant engine/platform versions, observable output or state readback, failure-path results and cleanup. Record an unrun engine target as **not run**, not passed. Do not restore a capability that reports success without performing the operation. Suggested prerequisites on a card refer to the relevant API or fixture, not completion of an entire phase.

## How much there is today

This roadmap outlines the comprehensive development plan for expanding the Unreal Engine Model Context Protocol (MCP) server into a **complete automation platform** capable of building full production projects (games, films, archviz, VR experiences, virtual production, etc.).

| | Capability records | `{tool, action}` pairs they keep callable |
| --- | --- | --- |
| 0.6.0, the stable release | 453 | 1,612 |
| 0.6.1-beta-c | 783 | 1,967 |
| **`dev`, 2026-12-22** | **795** | **1,980** |
| The intended surface, all Unreal Engine subsystems and major plugin integrations | | ~2,825 actions, a **planning estimate and not a measured count** |

The counts are reproducible from `src/tools/catalog/capabilities/generated/canonical-registry.generated.json`: the record count is its `recordCount` (the length of its `records` array), and 1,980 is the size of the set of distinct `legacyIds` entries flattened as `tool + '.' + action` across all records. Folded families dispatch several such pairs from one record.

- **All of it is tracked through the 23 internal canonical parent tools**, served by the plugin. The public MCP surface on both transports is the single `unreal` gateway tool (an app signed in through remote access also gets `unreal_look`, its read-only twin, which runs the read capabilities); the 23 parents are reachable only through `unreal.execute` (see [`gateway-client-guide.md`](gateway-client-guide.md)).
- **Complete and Partial** below describe the documented catalog surface as of this sync. The Partial phases list what the catalog does **not** currently offer.
- **Phase 31+ remains the planned expansion area.** Actions are already seeded through existing canonical tools in Phases 31-37, 39-41, 43, 45, 46 and 48 (each phase that gained actions since 0.6.0 names them under **New since 0.6.0**, often by other names than the planned ones, through the bridge plugins and domain packs); Phases 38, 42, 44 and 47 have none of their planned integrations.

## What a checked box means

A ticked item means the action is **documented and backed by a capability record** in the current catalog.

> [!IMPORTANT]
> It is not a claim of universal live verification. **Full platform and engine-version compatibility requires running the engine tests on each target**; the plugin declares support for UE 5.0-5.9 but most actions have only been exercised on a subset of those versions.

`npm run test:unit` runs real TypeScript behaviour tests and mock-based tests alongside the source-contract gates, and `npm run test:params` audits declared parameters against the catalog and integration cases — none of that replaces running the integration suite (`npm test`) against a live Unreal editor.

<a id="phase-01"></a>
## Phase 1: Architecture & Foundation (Completed)

- [x] **Native C++ Bridge**: Replace Python-based bridge with native C++ WebSocket plugin.
- [x] **Consolidated Tools**: Unify disparate tools into cohesive domains (`manage_asset`, `control_actor`, etc.).
- [x] **Modular Server**: Refactor monolithic `index.ts` into specialized subsystems (`ServerSetup`, `HealthMonitor`, `ResourceHandler`). The TypeScript runtime they belonged to has since been removed: the package is the stdio proxy.
- [x] **Performance Optimization**: Pure TypeScript implementation for all math/JSON operations (WASM removed - FFI overhead made it 4-33x slower).
- [x] **Offline Capabilities**: Implement file-based fallback for project settings (`DefaultEngine.ini`).

<a id="phase-02"></a>
## Phase 2: Graph & Logic Automation (Completed)

**New since 0.6.0:** `manage_blueprint` reads a graph back as a program: `slice_function` and `slice_variable` (what a value depends on), `explain_function` and `explain_variable` (why something did not run); `manage_asset simplify_blueprint_graph` and `simplify_material_graph` make a graph smaller by equality saturation; `export_graph_ir`, `diff_graph_ir` and `apply_graph_ir` treat any node graph as one graph form; `control_editor fuzz_blueprint` tests a Blueprint with generated input; `manage_blueprint convert_actors_to_blueprint` and `set_blueprint_parent_class`.

- [x] **Blueprint Graphs**: Add/remove nodes, pins, and properties (`manage_blueprint` graph actions).
- [x] **Material Graphs**: Edit material expressions and connections (`manage_asset` material actions).
- [x] **Niagara Graphs**: Edit emitters, modules, and parameters (`manage_effect` actions).
- [x] **Behavior Trees**: Edit AI behavior trees, tasks, and decorators (`manage_ai`).
- [x] **Environment**: Unified environment builder (`build_environment`) for landscape, foliage, and proc-gen.

<a id="phase-03"></a>
## Phase 3: Cinematic & Visual Automation (Completed)

- [x] **Sequencer**: Full control over Level Sequences (create, play, tracks, keys, bindings).
- [x] **Audio**: Create SoundCues, play sounds, set mixes (`create_sound_cue`, `play_sound_at_location`).
- [x] **Landscape**: Sculpting, painting layers, modifying heightmaps (`sculpt_landscape`, `paint_landscape_layer`).
- [x] **Foliage**: Painting foliage instances and procedural spawning (`paint_foliage`).

<a id="phase-04"></a>
## Phase 4: System & Developer Experience (Completed)

- [x] **Pipeline Integration**: Direct UBT execution, answered when it ends with its return code, its error lines and the last 120 lines of output.
- [x] **Documentation**: Comprehensive handler mappings and API references.
- [x] **Metrics Dashboard**: `ue://health` view backed by bridge/server metrics.
- [x] **UE 5.7 Support**: Full compatibility with Unreal Engine 5.7 (Control Rig, Subobject Data); implemented and working.

<a id="phase-05"></a>
## Infrastructure Improvements (Completed)

- [x] **Native MCP Streaming Transport**: Optional native `/mcp` HTTP/SSE transport supports SSE sessions and streamed `tools/call` responses.
- [x] **Baseline Observability Routes**: `system_control` dispatches `run_tests`, log `subscribe`/`unsubscribe`, and Unreal Insights `start_session`.
- [x] **Real-time Test/Log Streams**: Editor automation/log events stream through WebSocket notifications and native `/mcp` SSE notification streams.
- [x] **Extensibility Framework**: Dynamic handler registration supports lower-snake-case C++ handlers (the JSON-configured action aliases were removed later).
- [x] **Remote Profiling**: Unreal Insights workflows cover trace status, capture, pause/resume, snapshot write/send, stop, and local trace metadata analysis.
- [x] **Restart-proof native sessions**: `unreal-engine-mcp-server proxy` fronts the plugin's `/mcp` over stdio, answering `NOT_CONNECTED` while the editor is down and reconnecting by itself.
- [x] **Discovery and version checks**: `server/discover` answers on native `/mcp` without a session (the stdio proxy relays it), and `unreal-engine-mcp-server doctor` names a proxy and a plugin from different releases and says to update the older.

## Context Reduction Initiative (Completed Workstream)

**Goal**: Reduce AI context overhead from ~78,000 tokens to ~25,000 tokens through multiple optimization strategies.

<details>
<summary><b>Its four parts</b>, all complete</summary>

### CRI-1: Schema Pruning (Complete)

**Issue**: [#106](https://github.com/ChiR24/Unreal_mcp/issues/106)

**Results**: ~23,000 token reduction

- [x] Remove "Supported actions:" lists from all tool descriptions (redundant with enum)
- [x] Remove "Use it when you need to:" bullet lists
- [x] Condense all descriptions to 1-2 sentences max
- [x] Remove parameter descriptions that just restate the parameter name
- [x] Audit and trim `manage_geometry`, `manage_asset`, `manage_effect`

### CRI-2: Common Schema Extraction (Complete)

**Issue**: [#108](https://github.com/ChiR24/Unreal_mcp/issues/108)

**Results**: ~8,000 token reduction

- [x] Move repeated parameters to `commonSchemas` in `tool-definition-utils.ts` (since replaced by the capability records)
- [x] Extract: `assetPath`, `actorName`, `location`, `rotation`, `scale`, `save`, `overwrite`
- [x] Define `standardResponse` schema for `success` and `message`
- [x] Update all tools to reference `commonSchemas`

### CRI-3: Dynamic Tool Loading (Complete)

**Issue**: [#109](https://github.com/ChiR24/Unreal_mcp/issues/109)

**Results**: ~50,000 token reduction (when using category filtering)

- [x] Add `listChanged: true` to server capabilities
- [x] Add `manage_tools` tool with `list_tools`, `list_categories`, enable/disable, status, and reset actions
- [x] Define tool categories: `core`, `world`, `gameplay`, `utility`, `all`
- [x] Filter tools by category in `ListToolsRequestSchema` handler
- [x] Client capability detection via `mcp-client-capabilities` package (removed with the TypeScript runtime: `tools/list` is the one static tool)
- [x] Backward compatibility: clients without `listChanged` support get ALL tools

### CRI-4: Strategic Tool Merging (Complete)

**Issue**: [#111](https://github.com/ChiR24/Unreal_mcp/issues/111)

**Results**: Consolidated the MCP surface to 23 canonical tools while keeping domain actions on parent tools. (Historical: those 23 were the public listing at the time. They were later made **internal** behind the single `unreal` gateway tool.)

#### Tool Consolidations
- [x] Blueprint graph and widget authoring actions live on `manage_blueprint`
- [x] Material authoring and texture actions live on `manage_asset`
- [x] Behavior Tree and navigation actions live on `manage_ai`
- [x] Sessions, game framework, and input actions live on `manage_networking`
- [x] Volumes live on `manage_level_structure`
- [x] Performance, UBT, tests, logs, and Python actions live on `system_control`
- [x] Skeleton and animation authoring actions live on `animation_physics`

#### Public Surface
- [x] Former child tool names are no longer exposed or accepted as direct MCP tool names
- [x] Action routing resolves consolidated actions on their canonical parent tools

</details>

# Advanced Capabilities Roadmap

The following phases represent the comprehensive expansion to enable **full project creation** - from simple prototypes to AAA-quality games, animated films, and virtual production pipelines.

<a id="phase-06"></a>
## Phase 6: Geometry & Mesh Creation (Complete)

**Goal**: Enable AI to CREATE actual 3D geometry, not just place existing meshes.<br>
**Tool**: `manage_geometry`<br>
**Status**: The ticked primitives, booleans, modeling operations, deformers, topology, mesh processing, UV operations, collision, LOD and Nanite items are documented and catalog-backed. This is not a live-tested claim for every engine version ([what a checked box means](#what-a-checked-box-means)).

<details>
<summary><b>The list</b>: all 59 ticked</summary>

### 6.1 Primitives
- [x] `create_box`, `create_sphere`, `create_cylinder`, `create_cone`
- [x] `create_torus`, `create_capsule`, `create_plane`, `create_disc`
- [x] `create_stairs`, `create_spiral_stairs`, `create_ring`
- [x] `create_ramp`, `create_arch`, `create_pipe`

### 6.2 Boolean/CSG Operations
- [x] `boolean_union`, `boolean_subtract`, `boolean_intersection`
- [x] `boolean_trim`, `self_union`

### 6.3 Modeling Operations
- [x] `extrude`, `inset`, `outset`
- [x] `bevel`, `offset_faces`, `shell`
- [x] `extrude_along_spline`
- [x] `chamfer`
- [x] `bridge`, `loft`, `sweep`
- [x] `revolve`
- [x] `mirror`, ~~`symmetrize`~~
- [x] `array_linear`, `array_radial`
- [x] `duplicate_along_spline`
- [x] `loop_cut`, `edge_split`
- [x] `poke`, ~~`triangulate`~~
- [x] `quadrangulate`

### 6.4 Deformers
- [x] `bend`, `twist`, `taper`
- [x] `noise_deform`, `smooth`
- [x] `stretch`
- [x] `lattice_deform`
- [x] `spherify`, `cylindrify`
- [x] `relax`
- [x] `displace_by_texture`

### 6.5 Mesh Processing
- [x] `subdivide` (`scheme`: PN tessellation, `catmull_clark`, `loop`, `bilinear`)
- [x] `simplify_mesh` (QEM decimation)
- [x] `remesh_uniform`
- [x] `weld_vertices`
- [x] `remove_degenerates`, `fill_holes`
- [x] `flip_normals`, `recalculate_normals`
- [x] `remesh_voxel`
- [x] `merge_vertices`
- [x] `recompute_tangents`

### 6.6 UV Operations
- [x] `auto_uv` (XAtlas)
- [x] `project_uv` (box projection)
- [x] `unwrap_uv`, `pack_uv_islands`
- [x] `transform_uvs`, ~~`scale_uvs`~~, ~~`rotate_uvs`~~

### 6.7 Collision Generation
- [x] `generate_collision` (convex, box, sphere, capsule, decomposition)
- [x] `generate_complex_collision`
- [x] `simplify_collision`

### 6.8 LOD & Output
- [x] `generate_lods`, `set_lod_settings`
- [x] `set_lod_screen_sizes`
- [x] `convert_to_static_mesh` (save DynamicMesh as StaticMesh asset)
- [x] `convert_to_nanite`

### 6.9 Mesh Query
- [x] `get_mesh_info` (vertex/triangle count, UV/normal status)
- [x] `raycast_mesh` (`inspect`): where rays meet a static mesh asset, with normal, material slot and decal rotation

### 6.10 Modeling Additions (0.6)
- [x] `create_sdf` (`create_primitive` `primitive: sdf`): smooth organic shapes, with mirror and repeat copies
- [x] `append_polygons`: a polygon cage in one call
- [x] `set_material_id`, and `region` to pick the triangles of the face operators
- [x] `bake_vertex_colors`: occlusion, edge, cavity and height masks
- [x] `morphology` (fillets through a voxel grid)

### 6.11 Additions since 0.6.0
- [x] `check_manifold`, `repair_manifold` (`mode` auto, exact or remesh; an open sheet is given `solidifyThickness`) and `winding_number`, in the spatial core
- [x] `mesh_boolean`: several operands chained into a new static mesh asset
- [x] `compile_hard_surface`, `audit_hard_surface`: a CSG and subdivision program, proved against its exact SDF
- [x] `compile_sculpt`: add, carve, inflate and paint strokes on a signed distance field
- [x] `bake_mesh_maps`: normal, AO, curvature, bent normal, height, ID and base colour from a high mesh onto a low one
- [x] `compile_texture_graph` (Texture Graph bridge plugin)
- [x] `harden_mesh` (`manage_asset`): an imported mesh made sound for the engine, its source geometry repaired

> **Note**: Geometry Collection for destruction is in Phase 46.1 (Chaos Destruction).

</details>

<a id="phase-07"></a>
## Phase 7: Skeletal Mesh & Rigging (Partial)

**Goal**: Enable creation and editing of animated characters with proper rigs.<br>
**Tool**: `animation_physics`<br>
**Status**: Partial. What is unticked or struck through below is not callable today ([what a checked box means](#what-a-checked-box-means)).

**New since 0.6.0:** `animation_physics` `assemble_modular_rig`, `fit_skeleton`, `solve_skin_weights` and `audit_skin_weights`, `compile_stylized_rig` and `verify_stylized_rom`.

<details>
<summary><b>The list</b>: 21 of 22 ticked</summary>

### 7.1 Skeleton Creation
- [x] `get_skeleton_info`, `list_bones`, `list_sockets` (query operations)
- [x] `create_socket`, `configure_socket`
- [x] `create_virtual_bone`
- [x] `rename_bone` (virtual bones only; regular bones require reimport)
- [x] `set_bone_transform` (reference pose modification)
- [x] `create_skeleton` (uses FReferenceSkeletonModifier)
- [x] `add_bone`, `remove_bone`, `set_bone_parent` (uses FReferenceSkeletonModifier)

### 7.2 Skin Weights
- [ ] `normalize_weights` (rebuilds mesh)
- [x] `prune_weights` (rebuilds mesh with threshold)
- [x] `auto_skin_weights` (triggers mesh rebuild)
- [x] `set_vertex_weights` (writes a named skin weight profile into the mesh's source data)
- [x] `copy_weights`, `mirror_weights` (the mesh's base skin weights, from another mesh or from its mirrored side)

### 7.3 Physics Asset
- [x] `create_physics_asset`, `list_physics_bodies`
- [x] `add_physics_body` (capsule, sphere, box)
- [x] `configure_physics_body` (mass, damping, collision)
- [x] `add_physics_constraint`
- [x] `configure_constraint_limits`

### 7.4 Cloth Setup (Basic)
> **Note**: Full cloth simulation configuration is in Phase 46.3 (Chaos Cloth). This section covers skeletal mesh cloth binding only.

- [x] `bind_cloth_to_skeletal_mesh`
- [x] `assign_cloth_asset_to_mesh`

### 7.5 Morph Targets
- [x] `create_morph_target`
- [x] `set_morph_target_deltas`
- [x] `import_morph_targets` (copies morph targets from another skeletal mesh)

</details>

<a id="phase-08"></a>
## Phase 8: Advanced Material Authoring (Complete)

**Goal**: Full material creation and shader authoring capabilities.<br>
**Tool**: `manage_asset`<br>
**Status**: Complete as listed ([what a checked box means](#what-a-checked-box-means)).

**New since 0.6.0:** `manage_asset` `simplify_material_graph`, `find_equivalent_materials`, `suggest_material_functions`, `share_material_parents` and `calibrate_material_costs`; `build_environment compile_measured_material` fits a Substrate slab to a measured BRDF, with `audit_measured_material`.

<details>
<summary><b>The list</b>: all 27 ticked</summary>

### 8.1 Material Creation
- [x] `create_material` (surface, deferred_decal, light_function, post_process, UI, volume)
- [x] `set_blend_mode` (opaque, masked, translucent, additive, modulate)
- [x] `set_shading_model` (default_lit, unlit, subsurface, clear_coat, two_sided_foliage, hair, eye, cloth)
- [x] `set_material_domain` (surface, deferred_decal, light_function, post_process, UI, volume)

### 8.2 Material Expressions (Node Graph)
- [x] `add_texture_sample`, `add_texture_coordinate`
- [x] `add_scalar_parameter`, `add_vector_parameter`
- [x] `add_static_switch_parameter`
- [x] `add_math_node` (add, multiply, divide, power, lerp, clamp, etc.)
- [x] `add_world_position`, `add_vertex_normal`, `add_pixel_depth`
- [x] `add_fresnel`, `add_reflection_vector`
- [x] `add_panner`, `add_rotator`
- [x] `add_noise`, `add_voronoi`
- [x] `add_if`, `add_switch`
- [x] `add_custom_expression` (HLSL code)
- [x] `connect_nodes`, `disconnect_nodes`

### 8.3 Material Functions & Layers
- [x] `create_material_function`
- [x] `add_function_input`, `add_function_output`
- [x] `use_material_function`

### 8.4 Material Instances
- [x] `create_material_instance`
- [x] `set_scalar_parameter_value`
- [x] `set_vector_parameter_value`
- [x] `set_texture_parameter_value`

### 8.5 Specialized Materials
- [x] `create_landscape_material`, `add_landscape_layer`, `configure_layer_blend`
- [x] `create_decal_material`
- [x] `create_post_process_material`

### 8.6 Utilities
- [x] `compile_material`
- [x] `get_material_info`

</details>

<a id="phase-09"></a>
## Phase 9: Texture Generation & Processing (Complete)

**Goal**: Procedural texture creation and processing.<br>
**Tool**: `manage_asset`<br>
**Status**: Complete as listed ([what a checked box means](#what-a-checked-box-means)).

**New since 0.6.0:** `manage_asset export_texture`.

<details>
<summary><b>The list</b>: all 18 ticked</summary>

### 9.1 Procedural Generation
- [x] `create_noise_texture` (Perlin or FBM, ridged, billow)
- [x] `create_gradient_texture` (linear, radial, angular)
- [x] `create_pattern_texture` (checker, grid, brick, dots, stripes)
- [x] `create_normal_from_height` (a Sobel gradient)
- [x] `create_ao_from_mesh`
- [x] `create_text_texture` (`create_texture` `kind: text`): words in any Font asset and face, fitted to the texture

### 9.2 Texture Processing
- [x] `resize_texture`
- [x] `adjust_levels`, `adjust_curves` (LUT-based curve adjustment)
- [x] `blur`, `sharpen`
- [x] `invert`, `desaturate`
- [x] `channel_pack`, `channel_extract` (extract R/G/B/A to grayscale)
- [x] `combine_textures` (blend modes)

### 9.3 Texture Settings
- [x] `set_compression_settings` (TC_Default, TC_Normalmap, TC_Masks, etc.)
- [x] `set_texture_group` (TEXTUREGROUP_World, Character, UI, etc.)
- [x] `set_lod_bias`
- [x] `configure_virtual_texture`
- [x] `set_streaming_priority`

### 9.4 Utility
- [x] `get_texture_info` (width, height, format, compression, mip count, sRGB, etc.)

</details>

<a id="phase-10"></a>
## Phase 10: Complete Animation System (Partial)

**Goal**: Full animation authoring from keyframes to state machines.<br>
**Tool**: `animation_physics`<br>
**Status**: Partial. What is unticked below is not callable today ([what a checked box means](#what-a-checked-box-means)).

**New since 0.6.0:** `animation_physics` `compile_ragdoll` and `prove_ragdoll`, `compile_physics_animation`, `compile_foot_lock`, `compile_squash_stretch`, `audit_locomotion`; facial animation (`make_lipsync`, `clean_facial_animation`, `retarget_facial_animation`, `bake_facial_layers`, `verify_facial_animation`); pose search and choosers (`create_pose_search_database`, `add_pose_search_entry`, `get_pose_search_database`, `get_chooser_table`).

<details>
<summary><b>The list</b>: 37 of 39 ticked</summary>

### 10.1 Animation Sequences
- [x] `create_animation_sequence`
- [x] `set_sequence_length`
- [x] `add_bone_track`
- [x] `set_bone_key` (location, rotation, scale at time)
- [x] `set_curve_key` (float curve at time)
- [x] `add_notify`, `add_notify_state`
- [x] `add_sync_marker`
- [x] `set_root_motion_settings`
- [x] `set_additive_settings`

### 10.2 Animation Montages
- [x] `create_montage`
- [x] `add_montage_section`
- [x] `add_montage_slot`
- [x] `set_section_timing`
- [x] `add_montage_notify`
- [x] `set_blend_in`, `set_blend_out`
- [x] `link_sections`

### 10.3 Blend Spaces
- [x] `create_blend_space_1d`
- [x] `create_blend_space_2d`
- [x] `add_blend_sample`
- [x] `set_axis_settings`
- [x] `set_interpolation_settings`
- [x] `create_aim_offset`, `add_aim_offset_sample`

### 10.4 Animation Blueprints
- [x] `create_anim_blueprint`
- [x] `add_state_machine`
- [x] `add_state`, `add_transition`
- [x] `set_transition_rules`
- [x] `add_blend_node`
- [x] `add_cached_pose`
- [x] `add_slot_node`
- [x] `add_layered_blend_per_bone`
- [x] `set_anim_graph_node_value`

### 10.5 Control Rig
- [x] `create_control_rig`
- [ ] `add_control`, `add_rig_unit`, `connect_rig_elements` - Control Rig GRAPH
  mutation. Marked done in error: the handlers shipped as unconditional
  NOT_SUPPORTED stubs behind an unpublished action, and were removed on
  2026-09-19. Doing this for real means driving URigVMController, not the
  asset-creation path create_control_rig uses.
- [x] `create_pose_library`

### 10.6 Retargeting
- [x] `create_ik_rig`
- [ ] `add_ik_chain`
- [x] `create_ik_retargeter`
- [x] `set_retarget_chain_mapping`

### 10.7 Utility
- [x] `get_animation_info`

</details>

<a id="phase-11"></a>
## Phase 11: Complete Audio System (Complete)

**Goal**: Full audio authoring including MetaSounds.<br>
**Tool**: `manage_audio`

**New since 0.6.0:** `manage_audio` `compile_acoustics`, `bake_impulse_response`, `compile_impact_sound`, `compile_soundscape`, `compile_adaptive_music` and `compile_sweeteners`, each with its `audit_*`; `play_adaptive_music`, `set_music_state`, `play_sweeteners`, `analyze_music`; `set_sound_volume`, `set_sound_looping`, `set_subtitles`.

<details>
<summary><b>The list</b>: all 24 ticked</summary>

### 11.1 Sound Cues (Expanded)
- [x] `create_sound_cue`
- [x] `add_cue_node` (wave_player, mixer, random, modulator, etc.)
- [x] `connect_cue_nodes`
- [x] `set_cue_attenuation`, `set_cue_concurrency`

### 11.2 MetaSounds
- [x] `create_metasound`
- [x] `add_metasound_node`
- [x] `connect_metasound_nodes`
- [x] `add_metasound_input`, `add_metasound_output`
- [x] `set_metasound_default`

### 11.3 Sound Classes & Mixes
- [x] `create_sound_class`, `set_class_properties`, `set_class_parent`
- [x] `create_sound_mix`, `add_mix_modifier`, `configure_mix_eq`

### 11.4 Attenuation & Spatialization
- [x] `create_attenuation_settings`
- [x] `configure_distance_attenuation`
- [x] `configure_spatialization`
- [x] `configure_occlusion`
- [x] `configure_reverb_send`

### 11.5 Dialogue System
- [x] `create_dialogue_voice`
- [x] `create_dialogue_wave`
- [x] `set_dialogue_context`

### 11.6 Effects
- [x] `create_reverb_effect`
- [x] `create_source_effect_chain`
- [x] `add_source_effect` (filter, eq, chorus, delay, etc.)
- [x] `create_submix_effect`

### 11.7 Utility
- [x] `get_audio_info`

</details>

<a id="phase-12"></a>
## Phase 12: Complete Niagara VFX System (Partial)

**Goal**: Full Niagara system authoring.<br>
**Tool**: `manage_effect`<br>
**Status**: Partial. What is unticked below is not callable today ([what a checked box means](#what-a-checked-box-means)).

**New since 0.6.0:** `manage_effect` `create_niagara_hlsl_module` and `audit_niagara`; `make_sparse_volume` and `make_vertex_animation`, each with its `verify_*`; `compile_juice`, `audit_juice` and `measure_juice` (hit stop, shake and flash, measured in Play).

<details>
<summary><b>The list</b>: 29 of 30 ticked</summary>

### 12.1 Systems & Emitters
- [x] `create_niagara_system`
- [x] `create_niagara_emitter`
- [x] `add_emitter_to_system`
- [x] `set_emitter_properties`

### 12.2 Module Library
- [x] `add_spawn_rate_module`, `add_spawn_burst_module`, `add_spawn_per_unit_module`
- [x] `add_initialize_particle_module`
- [x] `add_particle_state_module`
- [x] `add_force_module` (gravity, drag, vortex, point_attraction, curl_noise)
- [x] `add_velocity_module`, `add_acceleration_module`
- [x] `add_size_module`, `add_color_module`
- [x] `add_sprite_renderer_module`
- [x] `add_mesh_renderer_module`
- [x] `add_ribbon_renderer_module`
- [x] `add_light_renderer_module`
- [x] `add_collision_module`
- [x] `add_kill_particles_module`
- [x] `add_camera_offset_module`

### 12.3 Parameters & Data Interfaces
- [x] `add_user_parameter` (float, int, bool, vector, color)
- [x] `set_parameter_value`, `bind_parameter_to_source`
- [x] `add_skeletal_mesh_data_interface`
- [x] `add_static_mesh_data_interface`
- [x] `add_spline_data_interface`
- [x] `add_audio_spectrum_data_interface`
- [x] `add_collision_query_data_interface`

### 12.4 Events & GPU
- [x] `add_event_generator`, `add_event_receiver`
- [ ] `configure_event_payload`
- [x] `enable_gpu_simulation`
- [x] `add_simulation_stage`

### 12.5 Utility
- [x] `get_niagara_info`
- [x] `validate_niagara_system`

</details>

<a id="phase-13"></a>
## Phase 13: Gameplay Ability System (GAS) (Partial)

**Goal**: Complete GAS implementation for abilities, effects, and attributes.<br>
**Tool**: `manage_gas`

**New since 0.6.0:** `manage_gas` `get_live_gas_state` and `audit_gas`.

<details>
<summary><b>The list</b>: 19 of 24 ticked</summary>

### 13.1 Components & Attributes
- [x] `add_ability_system_component`
- [x] `configure_asc` (replication mode: Full, Mixed or Minimal)
- [x] `create_attribute_set`
- [x] `add_attribute` (health, mana, stamina, damage, armor, etc.)
- [x] `set_attribute_base_value`, ~~`set_attribute_clamping`~~

### 13.2 Gameplay Abilities
- [x] `create_gameplay_ability`
- [x] `set_ability_tags`
- [x] `set_ability_costs`, `set_ability_cooldown`
- [ ] `set_ability_targeting`
- [ ] `add_ability_task`
- [x] `set_activation_policy`, `set_instancing_policy`

### 13.3 Gameplay Effects
- [x] `create_gameplay_effect`
- [x] `set_effect_duration` (instant, infinite, duration)
- [x] `add_effect_modifier` (attribute, operation, magnitude)
- [x] `set_modifier_magnitude` (ScalableFloat or SetByCaller)
- [x] `add_effect_execution_calculation`
- [x] `add_effect_cue`
- [x] `set_effect_stacking`
- [x] `set_effect_tags` (granted, application, removal)

### 13.4 Gameplay Cues
- [x] `create_gameplay_cue_notify` (static, actor)
- [ ] `configure_cue_trigger`
- [ ] `set_cue_effects` (particles, sounds, camera_shake)
- [ ] `add_tag_to_asset`

### 13.5 Utility
- [x] `get_gas_info`

> **Note**: Gameplay Tag creation and management is in Phase 31.3 (Data & Persistence).

</details>

<a id="phase-14"></a>
## Phase 14: Character & Movement System (Partial)

**Goal**: Complete character setup with advanced movement.<br>
**Tool**: `manage_character`<br>
**Status**: Partial. What is unticked below is not callable today ([what a checked box means](#what-a-checked-box-means)).

**New since 0.6.0:** `manage_character` `tune_gameplay_camera` and `verify_gameplay_camera`, `compile_camera_envelope` and `audit_camera_envelope`.

<details>
<summary><b>The list</b>: 9 of 19 ticked</summary>

### 14.1 Character Creation
- [x] `create_character_blueprint`
- [x] `configure_capsule_component`
- [x] `configure_mesh_component`
- [x] `configure_camera_component`

### 14.2 Movement Component
- [x] `configure_movement_speeds` (walk, run, crouch, swim, fly; a sprint is game logic)
- [x] `configure_jump` (height, air_control, double_jump)
- [x] `configure_rotation` (orient_to_movement, use_controller_rotation)
- [ ] `add_custom_movement_mode`
- [x] `configure_nav_movement`

### 14.3 Advanced Movement
- [ ] `setup_mantling`
- [ ] `setup_vaulting`
- [ ] `setup_climbing`
- [ ] `setup_sliding`
- [ ] `setup_wall_running`
- [ ] `setup_grappling`

### 14.4 Footsteps System
> **Note**: Physical Material creation is in Phase 34.5 (Physics Materials).

- [ ] `setup_footstep_system`
- [ ] `map_surface_to_sound`
- [ ] `configure_footstep_fx`

### 14.5 Utility
- [x] `get_character_info`

</details>

<a id="phase-15"></a>
## Phase 15: Combat & Weapons System (Partial)

**Goal**: Complete combat implementation.<br>
**Tool**: `manage_combat`<br>
**Status**: Partial. What is unticked below is not callable today ([what a checked box means](#what-a-checked-box-means)).

**New since 0.6.0:** `manage_combat` `compile_combat_feel`, `compile_weapon_handling` and `compile_boss_encounter`, each with its `audit_*`.

<details>
<summary><b>The list</b>: 11 of 30 ticked</summary>

### 15.1 Weapon Base
- [x] `create_weapon_blueprint`
- [x] `configure_weapon_mesh`, ~~`configure_weapon_sockets`~~
- [ ] `set_weapon_stats` (damage, fire_rate, range, spread)

### 15.2 Firing Modes
- [ ] `configure_hitscan`
- [x] `configure_projectile`
- [ ] `configure_spread_pattern`
- [ ] `configure_recoil_pattern`
- [ ] `configure_aim_down_sights`

### 15.3 Projectiles
- [x] `create_projectile_blueprint`
- [x] `configure_projectile_movement`
- [x] `configure_projectile_collision`
- [x] `configure_projectile_homing`

### 15.4 Damage System
- [x] `create_damage_type`
- [ ] `configure_damage_execution`
- [x] `setup_hitbox_component`

### 15.5 Weapon Features
- [ ] `setup_reload_system`
- [ ] `setup_ammo_system`
- [x] `setup_attachment_system`
- [ ] `setup_weapon_switching`

### 15.6 Effects
- [ ] `configure_muzzle_flash`
- [ ] `configure_tracer`
- [ ] `configure_impact_effects`
- [ ] `configure_shell_ejection`

### 15.7 Melee Combat
- [ ] `create_melee_trace`
- [ ] `configure_combo_system`
- [ ] `create_hit_pause` (hitstop)
- [ ] `configure_hit_reaction`
- [ ] `setup_parry_block_system`
- [ ] `configure_weapon_trails`

### 15.8 Utility
- [x] `get_combat_info`

</details>

<a id="phase-16"></a>
## Phase 16: Complete AI System (Complete)

**Goal**: Full AI pipeline with EQS, perception, and smart objects.<br>
**Tool**: `manage_ai`<br>
**Status**: Complete as listed ([what a checked box means](#what-a-checked-box-means)).

**New since 0.6.0:** proofs over the built navigation mesh (`manage_ai prove_reachable`, `verify_lock_and_key`, `verify_traversal`); `generate_flow_field`, `plan_racing_line` and `plan_crowd_schedule`, each with its `verify_*`, and `measure_racing_car`; `compile_squad_tactics` (soldiers that fight by an HTN plan), `compile_stealth` (guards that see by light and hear through walls) and `compile_companion`, each with its `audit_*`; `build_parkour_course`; `place_smart_objects` and `verify_smart_objects`; `verify_state_tree`, `verify_nne_model`, `get_live_ai_state`.

<details>
<summary><b>The list</b>: all 33 ticked</summary>

### 16.1 AI Controller
- [x] `create_ai_controller`
- [x] `assign_behavior_tree`, `assign_blackboard`

### 16.2 Blackboard
- [x] `create_blackboard_asset`
- [x] `add_blackboard_key` (bool, int, float, vector, rotator, object, class, enum, name, string)
- [x] `set_key_instance_synced`

### 16.3 Behavior Tree (Expanded)
- [x] `create_behavior_tree`
- [x] `add_composite_node` (selector, sequence, parallel, simple_parallel)
- [x] `add_task_node` (move_to, rotate_to_face, wait, play_animation, play_sound, run_eqs_query, etc.)
- [x] `add_decorator` (blackboard, cooldown, cone_check, does_path_exist, is_at_location, loop, time_limit, force_success)
- [x] `add_service` (default_focus, run_eqs)
- [x] `configure_bt_node`

### 16.4 Environment Query System (EQS)
- [x] `create_eqs_query`
- [x] `add_eqs_generator` (ActorsOfClass, CurrentLocation, Donut, OnCircle, PathingGrid, SimpleGrid, Composite)
- [x] `add_eqs_context` (Querier, Item, or Custom with a context class)
- [x] `add_eqs_test` (distance, dot, overlap, pathfinding, project, random, trace, gameplay_tags)
- [x] `configure_test_scoring`

### 16.5 Perception System
- [x] `add_ai_perception_component`
- [x] `configure_sight_config` (radius, angle, age, detection_by_affiliation)
- [x] `configure_hearing_config` (radius)
- [x] `configure_damage_sense_config`
- [x] `set_perception_team`

### 16.6 State Trees (UE5.3+)
- [x] `create_state_tree`
- [x] `add_state_tree_state`
- [x] `add_state_tree_transition`
- [x] `configure_state_tree_task`

### 16.7 Smart Objects
- [x] `create_smart_object_definition`
- [x] `add_smart_object_slot`
- [x] `configure_slot_behavior`
- [x] `add_smart_object_component`

### 16.8 Mass AI (Crowds)
- [x] `create_mass_entity_config`
- [x] `configure_mass_entity`
- [x] `add_mass_spawner`

### 16.9 Utility
- [x] `get_ai_info`

</details>

<a id="phase-17"></a>
## Phase 17: Inventory & Items System (Partial)

**Goal**: Complete inventory and item management.<br>
**Tool**: `manage_inventory`<br>
**Status**: Partial. What is unticked below is not callable today ([what a checked box means](#what-a-checked-box-means)).

**New since 0.6.0:** `manage_inventory audit_economy`.

<details>
<summary><b>The list</b>: 16 of 33 ticked</summary>

### 17.1 Data Assets
- [x] `create_item_data_asset`
- [x] `set_item_properties` (properties object)
- [x] `create_item_category`
- [x] `assign_item_category`

### 17.2 Inventory Component
- [ ] `create_inventory_component`
- [ ] `configure_inventory_slots`
- [ ] `add_inventory_functions`
- [ ] `configure_inventory_events`
- [x] `set_inventory_replication`

### 17.3 Pickups
- [ ] `create_pickup_actor`
- [ ] `configure_pickup_interaction`
- [ ] `configure_pickup_respawn`
- [ ] `configure_pickup_effects`

### 17.4 Equipment
- [ ] `create_equipment_component`
- [ ] `define_equipment_slots`
- [ ] `configure_equipment_effects`
- [ ] `add_equipment_functions`
- [ ] `configure_equipment_visuals`

### 17.5 Loot System
- [x] `create_loot_table`
- [x] `add_loot_entry`
- [ ] `configure_loot_drop`
- [x] `set_loot_quality_tiers`

### 17.6 Crafting
- [x] `create_crafting_recipe`
- [x] `configure_recipe_requirements`
- [x] `create_crafting_station`
- [ ] `add_crafting_component`

### 17.7 Additional Actions
- [x] `configure_item_stacking`
- [x] `set_item_icon`
- [x] `add_recipe_ingredient`
- [x] `remove_loot_entry`
- [ ] `configure_inventory_weight`
- [ ] `configure_station_recipes`

### 17.8 Utility
- [x] `get_inventory_info`

</details>

<a id="phase-18"></a>
## Phase 18: Interaction System (Partial)

**Goal**: Complete interaction framework.<br>
**Tool**: `manage_interaction`<br>
**Status**: Partial. What is unticked below is not callable today ([what a checked box means](#what-a-checked-box-means)).

<details>
<summary><b>The list</b>: 12 of 22 ticked</summary>

### 18.1 Interaction Component
- [x] `create_interaction_component`
- [x] `configure_interaction_trace`
- [ ] `configure_interaction_widget`
- [ ] `add_interaction_events`

### 18.2 Interactables
- [x] `create_interactable_interface`
- [x] `create_door_actor`
- [x] `configure_door_properties`
- [x] `create_switch_actor`
- [x] `configure_switch_properties`
- [x] `create_chest_actor`
- [x] `configure_chest_properties`
- [x] `create_lever_actor`

> **Note**: Pickup actors are in Phase 17.3 (Inventory - Pickups).

### 18.3 Destructibles
- [ ] `setup_destructible_mesh`
- [ ] `configure_destruction_levels`
- [ ] `configure_destruction_effects`
- [ ] `configure_destruction_damage`
- [ ] `add_destruction_component`

### 18.4 Trigger System
- [x] `create_trigger_actor`
- [ ] `configure_trigger_events`
- [ ] `configure_trigger_filter`
- [ ] `configure_trigger_response`

### 18.5 Utility
- [x] `get_interaction_info`

</details>

<a id="phase-19"></a>
## Phase 19: Complete UI/UX System (Partial)

**Goal**: Full UMG widget authoring capabilities.<br>
**Tool**: `manage_blueprint`<br>
**Status**: Partial. What is unticked below is not callable today ([what a checked box means](#what-a-checked-box-means)).

**New since 0.6.0:** view models (`manage_blueprint` `add_widget_viewmodel`, `bind_widget_viewmodel`, `list_viewmodels`, `read_widget_viewmodels`, `remove_widget_viewmodel`, `set_field_notify`; UE 5.4 and later); `compile_diegetic_hud` and `compile_ui_theme`, each with its `audit_*`.

<details>
<summary><b>The list</b>: 37 of 39 ticked</summary>

### 19.1 Widget Creation
- [x] `create_widget_blueprint`
- [x] `set_widget_parent_class`

### 19.2 Layout Panels
- [x] `add_canvas_panel`
- [x] `add_horizontal_box`, `add_vertical_box`
- [x] `add_overlay`, `add_grid_panel`, `add_uniform_grid`
- [x] `add_wrap_box`, `add_scroll_box`
- [x] `add_size_box`, `add_scale_box`
- [x] `add_border`

### 19.3 Common Widgets
- [x] `add_text_block`, `add_rich_text_block`
- [x] `add_image`, `add_button`
- [x] `add_check_box`, `add_slider`
- [x] `add_progress_bar`
- [x] `add_text_input` (`inputType` single: an editable text box; multi: a multi-line one)
- [x] `add_combo_box`, `add_spin_box`
- [x] `add_list_view`, `add_tree_view`

### 19.4 Layout & Styling
- [x] `set_anchor`, `set_alignment`
- [x] `set_position`, `set_size`
- [x] `set_padding`, `set_z_order`
- [x] `set_render_transform`, `set_clipping`
- [x] `set_visibility`, `set_style`

### 19.5 Bindings & Events
- [ ] `create_property_binding`
- [x] `bind_text`, `bind_visibility`, `bind_color`, `bind_enabled`
- [x] `bind_on_clicked`, `bind_on_hovered`, `bind_on_value_changed`

### 19.6 Widget Animations
- [x] `create_widget_animation`
- [x] `add_animation_track` (transform, translation, scale, angle, shear, color, opacity)
- [x] `add_animation_keyframe`
- [ ] `set_animation_loop`

### 19.7 UI Templates
- [x] `create_main_menu`, `create_pause_menu`
- [x] `create_settings_menu` (`settingsType`: all, graphics, audio, controls)
- [x] `create_loading_screen`
- [x] `create_hud_widget`
- [x] `add_health_bar`, `add_ammo_counter`, `add_minimap`
- [x] `add_crosshair`, `add_compass`
- [x] `add_interaction_prompt`, `add_objective_tracker`
- [x] `add_damage_indicator`
- [x] `create_inventory_ui`
- [x] `create_dialog_widget`, `create_radial_menu`

### 19.8 Utility
- [x] `get_widget_info`
- [x] `preview_widget`

</details>

<a id="phase-20"></a>
## Phase 20: Networking & Multiplayer (Partial)

**Goal**: Complete networking and replication system.<br>
**Tool**: `manage_networking`<br>
**Status**: Partial. What is unticked below is not callable today ([what a checked box means](#what-a-checked-box-means)).

**New since 0.6.0:** `manage_networking` `configure_iris` and `configure_lag_compensation`, each with its `verify_*`; `test_rollback`, `test_corrections`, `audit_replication` and `audit_input`.

<details>
<summary><b>The list</b>: 26 of 27 ticked</summary>

### 20.1 Replication
- [x] `set_property_replicated`
- [x] `set_replication_condition` (COND_None, COND_OwnerOnly, COND_SkipOwner, COND_SimulatedOnly, etc.)
- [x] `configure_net_update_frequency`
- [x] `configure_net_priority`
- [x] `set_net_dormancy`
- [x] `configure_replication_graph`

### 20.2 RPCs
- [x] `create_rpc_function` (Server, Client, NetMulticast)
- [x] `configure_rpc_validation`
- [x] `set_rpc_reliability`

### 20.3 Authority & Ownership
- [x] `set_owner`
- [x] `set_autonomous_proxy`
- [x] `check_has_authority`
- [x] `check_is_locally_controlled`

### 20.4 Network Relevancy
- [x] `configure_net_cull_distance`
- [x] `set_always_relevant`
- [x] `set_only_relevant_to_owner`

### 20.5 Net Serialization
- [ ] `configure_net_serialization`
- [x] `set_replicated_using`
- [x] `configure_push_model`

### 20.6 Network Prediction
- [x] `configure_client_prediction`
- [x] `configure_server_correction`
- [x] `add_network_prediction_data`
- [x] `configure_movement_prediction`

### 20.7 Connection & Session
- [x] `configure_net_driver`
- [x] `set_net_role`
- [x] `configure_replicated_movement`

### 20.8 Utility
- [x] `get_networking_info`

</details>

<a id="phase-21"></a>
## Phase 21: Game Framework (Partial)

**Goal**: Complete game mode and session management.<br>
**Tool**: `manage_networking`<br>
**Status**: Partial. What is unticked below is not callable today ([what a checked box means](#what-a-checked-box-means)).

<details>
<summary><b>The list</b>: 15 of 20 ticked</summary>

### 21.1 Core Classes
- [x] `create_game_mode`
- [x] `create_game_state`
- [x] `create_player_controller`
- [x] `create_player_state`
- [x] `create_game_instance`
- [x] `create_hud_class`

### 21.2 Game Mode Configuration
- [x] `set_default_pawn_class`
- [x] `set_player_controller_class`
- [x] `set_game_state_class`
- [x] `set_player_state_class`
- [x] `configure_game_rules`

### 21.3 Match Flow
- [ ] `setup_match_states` (waiting, warmup, in_progress, post_match)
- [ ] `configure_round_system`
- [ ] `configure_team_system`
- [ ] `configure_scoring_system`
- [ ] `configure_spawn_system`

### 21.4 Player Management
- [x] `configure_player_start`
- [x] `set_respawn_rules`
- [x] `configure_spectating`

### 21.5 Utility
- [x] `get_game_framework_info`

</details>

<a id="phase-22"></a>
## Phase 22: Sessions & Local Multiplayer (Partial)

**Goal**: Session management and split-screen support.<br>
**Tool**: `manage_networking`

<details>
<summary><b>The list</b>: 12 of 16 ticked</summary>

### 22.1 Session Management (Local/LAN)
> **Note**: Online session management (matchmaking, lobbies) is in Phase 43 (Online Services). This section covers local/LAN sessions only.

- [ ] `configure_local_session_settings`
- [x] `configure_session_interface`

### 22.2 Local Multiplayer
- [x] `configure_split_screen`
- [x] `set_split_screen_type` (horizontal, vertical, grid)
- [x] `add_local_player`
- [x] `remove_local_player`

### 22.3 LAN
- [x] `configure_lan_play`
- [x] `host_lan_server`
- [x] `join_lan_server`

### 22.4 Voice Chat
- [x] `enable_voice_chat`
- [x] `configure_voice_settings`
- [ ] `set_voice_channel`
- [x] `mute_player`
- [ ] `set_voice_attenuation`
- [ ] `configure_push_to_talk`

### 22.5 Utility
- [x] `get_sessions_info`

</details>

<a id="phase-23"></a>
## Phase 23: World & Level Structure (Partial)

**Goal**: Complete level and world management.<br>
**Tool**: `manage_level_structure`<br>
**Status**: Partial. What is unticked below is not callable today ([what a checked box means](#what-a-checked-box-means)).

**New since 0.6.0:** `manage_level_structure` `generate_dungeon` and `generate_scenario` (generated, then proved playable), `audit_arena`, `audit_world_partition`; `manage_blueprint compile_vertical_slice` and `audit_vertical_slice` (keys, treasures and goals placed where the level still plays through); `manage_level set_current_level` and `move_actors_to_level`.

<details>
<summary><b>The list</b>: 15 of 16 ticked</summary>

### 23.1 Levels
- [x] `create_level`, `create_sublevel`
- [x] `configure_level_streaming`
- [x] `set_streaming_distance`
- [ ] `configure_level_bounds`

### 23.2 World Partition (Expanded)
- [x] `enable_world_partition`
- [x] `configure_grid_size`
- [x] `create_data_layer`
- [x] `assign_actor_to_data_layer`
- [x] `configure_hlod_layer`
- [x] `create_minimap_volume`

### 23.3 Level Blueprint
- [x] `open_level_blueprint`
- [x] `add_level_blueprint_node`
- [x] `connect_level_blueprint_nodes`

### 23.4 Level Instances
- [x] `create_level_instance`
- [x] `create_packed_level_actor`

### 23.5 Utility
- [x] `get_level_structure_info`

</details>

<a id="phase-24"></a>
## Phase 24: Volumes & Zones (Complete)

**Goal**: Complete volume and trigger system.<br>
**Tool**: `manage_level_structure`<br>
**Status**: Complete as listed ([what a checked box means](#what-a-checked-box-means)).

<details>
<summary><b>The list</b>: all 16 ticked</summary>

### 24.1 Trigger Volumes
- [x] `create_trigger_volume`
- [x] `create_trigger_box`, `create_trigger_sphere`, `create_trigger_capsule`

### 24.2 Gameplay Volumes
- [x] `create_blocking_volume`
- [x] `create_kill_z_volume`
- [x] `create_pain_causing_volume`
- [x] `create_physics_volume`
- [x] `create_audio_volume`, `create_reverb_volume`
- [x] `create_cull_distance_volume`
- [x] `create_precomputed_visibility_volume`
- [x] `create_lightmass_importance_volume`
- [x] `create_nav_mesh_bounds_volume`
- [x] `create_nav_modifier_volume`
- [x] `create_camera_blocking_volume`

> **Note**: Post Process Volume configuration is in Phase 29.5 (Post Processing).

### 24.3 Volume Configuration
- [x] `set_volume_extent`
- [x] `set_volume_properties`

### 24.4 Utility
- [x] `get_volumes_info`

</details>

<a id="phase-25"></a>
## Phase 25: Navigation System (Complete)

**Goal**: Complete navigation mesh and pathfinding.<br>
**Tool**: `manage_ai`

<details>
<summary><b>The list</b>: all 11 ticked</summary>

### 25.1 NavMesh
- [x] `configure_nav_mesh_settings`
- [x] `set_nav_agent_properties` (radius, height, step_height)
- [x] `rebuild_navigation`

### 25.2 Nav Modifiers
- [x] `create_nav_modifier_component`
- [x] `set_nav_area_class`
- [x] `configure_nav_area_cost`

### 25.3 Nav Links
- [x] `create_nav_link_proxy`
- [x] `configure_nav_link` (start, end, direction, snap_radius)
- [x] `set_nav_link_type` (simple, smart)
- [x] `create_smart_link`
- [x] `configure_smart_link_behavior`

</details>

<a id="phase-26"></a>
## Phase 26: Spline System (Complete)

**Goal**: Complete spline-based content creation.<br>
**Tool**: `build_environment`<br>
**Status**: Complete as listed ([what a checked box means](#what-a-checked-box-means)).

<details>
<summary><b>The list</b>: all 20 ticked</summary>

### 26.1 Spline Creation
- [x] `create_spline_actor`
- [x] `add_spline_point`, `remove_spline_point`
- [x] `set_spline_point_position`
- [x] `set_spline_point_tangents`
- [x] `set_spline_point_rotation`, `set_spline_point_scale`
- [x] `set_spline_type` (Linear, Curve, Constant, CurveClamped, CurveCustomTangent)

### 26.2 Spline Mesh
- [x] `create_spline_mesh_component`
- [x] `set_spline_mesh_asset`
- [x] `configure_spline_mesh_axis`
- [x] `set_spline_mesh_material`

### 26.3 Spline Mesh Array
- [x] `scatter_meshes_along_spline`
- [x] `configure_mesh_spacing`
- [x] `configure_mesh_randomization`

### 26.4 Quick Templates
- [x] `create_road_spline`
- [x] `create_river_spline`
- [x] `create_fence_spline`
- [x] `create_wall_spline`
- [x] `create_cable_spline`
- [x] `create_pipe_spline`

### 26.5 Utility
- [x] `get_splines_info`

</details>

<a id="phase-27"></a>
## Phase 27: PCG Framework (Complete)

**Goal**: Complete procedural content generation.<br>
**Tool**: `manage_pcg`<br>
**Status**: Complete as listed: PCG graphs, nodes, samplers, spawners, execution and partition grids ([what a checked box means](#what-a-checked-box-means)).

**New since 0.6.0:** `manage_pcg` `compile_biome`, `verify_biome` and `decompile_placement` (a placement read back as rules).

<details>
<summary><b>The list</b>: all 23 ticked</summary>

### 27.1 Graph Management
- [x] `create_pcg_graph`, `create_pcg_subgraph`
- [x] `add_pcg_node`
- [x] `connect_pcg_pins`
- [x] `set_pcg_node_settings`

### 27.2 Input Nodes
- [x] `add_landscape_data_node`
- [x] `add_spline_data_node`
- [x] `add_volume_data_node`
- [x] `add_actor_data_node`
- [x] `add_texture_data_node`

### 27.3 Point Operations
- [x] `add_surface_sampler`, `add_mesh_sampler`
- [x] `add_spline_sampler`, `add_volume_sampler`
- [x] `add_bounds_modifier`
- [x] `add_density_filter`, `add_height_filter`
- [x] `add_slope_filter`, `add_distance_filter`
- [x] `add_bounds_filter`, `add_self_pruning`
- [x] `add_transform_points`
- [x] `add_project_to_surface`
- [x] `add_copy_points`, `add_merge_points`

### 27.4 Spawning
- [x] `add_static_mesh_spawner`
- [x] `add_actor_spawner`
- [x] `add_spline_spawner`

### 27.5 Execution
- [x] `execute_pcg_graph`
- [x] `set_pcg_partition_grid_size`

</details>

<a id="phase-28"></a>
## Phase 28: Environment Systems (Complete)

**Goal**: Complete environment (sky, weather, water).<br>
**Tool**: `build_environment`<br>
**Status**: Complete as listed ([what a checked box means](#what-a-checked-box-means)).

**New since 0.6.0:** `build_environment` compiles whole pieces of a world and judges them: `compile_terrain`, `compile_vegetation`, `compile_weather_cycle`, `compile_building`, `compile_interior` and `place_decals`, each with its `audit_*`; `compile_floor_plan`, `compile_city_block`, `compile_weathering`, `generate_rivers`, `plan_road_network`; lanes and traffic (`build_lane_graph`, `verify_lane_graph`, `simulate_traffic`, `populate_lanes`, `verify_lane_agents`; ZoneGraph bridge plugin); water (`fit_buoyancy`, `setup_swimming`, `verify_water`, `verify_underwater`).

<details>
<summary><b>The list</b>: all 38 ticked</summary>

### 28.1 Landscape (Expanded)
- [x] `create_landscape`
- [x] `import_heightmap`, `export_heightmap`
- [x] `sculpt_landscape` (Raise, Lower, Flatten; erosion is `erode_landscape`)
- [x] `paint_landscape_layer`
- [x] `create_landscape_layer_info`
- [x] `configure_landscape_material`
- [x] `create_landscape_grass_type`
- [x] `configure_landscape_splines`
- [x] `configure_landscape_lod`
- [x] `create_landscape_streaming_proxy`

### 28.2 Foliage (Expanded)
- [x] `create_foliage_type`
- [x] `configure_foliage_mesh`
- [x] `configure_foliage_placement` (density, scale, rotation, align)
- [x] `configure_foliage_lod`, `configure_foliage_collision`, `configure_foliage_culling`
- [x] `paint_foliage_instances`, `remove_foliage_instances`

### 28.3 Sky & Atmosphere
- [x] `configure_sky_atmosphere`
- [x] `configure_sky_light`
- [x] `configure_directional_light_atmosphere`
- [x] `configure_exponential_height_fog`
- [x] `configure_volumetric_cloud`
- [x] `create_sky_sphere`

### 28.4 Weather
- [x] `create_weather_system`
- [x] `configure_rain_particles`
- [x] `configure_snow_particles`
- [x] `configure_wind`
- [x] `configure_lightning`

### 28.5 Time of Day
- [x] `create_time_of_day_system`
- [x] `configure_sun_position`
- [x] `configure_light_color_curve`
- [x] `configure_sky_color_curve`

### 28.6 Water (Water Plugin)
- [x] `create_water_body_ocean`
- [x] `create_water_body_lake`
- [x] `create_water_body_river`
- [x] `create_water_body_custom`
- [x] `configure_water_waves`
- [x] `configure_water_material`
- [x] `configure_water_collision`
- [x] `create_buoyancy_component`

</details>

<a id="phase-29"></a>
## Phase 29: Advanced Lighting & Rendering (Code Complete; Live Verification Pending)

**Goal**: Complete lighting and post-processing.<br>
**Tool**: `build_environment` exposes the rendering actions, with seeded `manage_asset` and `manage_level_structure` support for render targets and volumes. The native bridge routes the public `build_environment` actions through the internal `manage_render` domain.<br>
**Status**: The listed actions are documented and catalog-backed (the `manage_render` C++ dispatch is split into per-concern files under `Render/McpRender*.cpp`). **What the checks here do and do not establish**: `npm run test:params` is a *static and schema* audit of the capability records — it compares declared parameters against the catalog and integration cases and reports 0 mismatches. It is **not** native runtime parity, not a native `/mcp` execution test, and **not** live proof that a handler does what it says. The live-acceptance verification record is **pending** — a headless Editor run and a sha256 evidence archive are not captured. Treat this section as "Code complete; verification record pending" rather than "live-tested".

**New since 0.6.0:** `build_environment` `compile_lighting_mood`, `compile_volumetric_lighting`, `compile_archviz_views`, and the looks held to the drawn frame, `compile_toon_look`, `compile_glass` and `compile_measured_material`, each with its `audit_*`; `configure_upscaler` and `verify_upscaler`; `predict_streaming`; `inspect audit_rendering`, `audit_style`, `compile_store_shots` and `audit_store_shots`.

<details>
<summary><b>The list</b>: all 36 ticked</summary>

### 29.1 Ray Tracing
- [x] `configure_ray_traced_shadows`
- [x] `configure_ray_traced_gi`
- [x] `configure_ray_traced_reflections`
- [x] `configure_ray_traced_ao`
- [x] `configure_path_tracing`

### 29.2 Light Channels
- [x] `set_light_channel`
- [x] `set_actor_light_channel`

### 29.3 Lightmass
- [x] `create_lightmass_volume`
- [x] `create_lightmass_importance_volume`
- [x] `configure_lightmass_settings`
- [x] `build_lighting_quality`
- [x] `configure_indirect_lighting_cache`

### 29.4 Reflections
- [x] `create_sphere_reflection_capture`
- [x] `create_box_reflection_capture`
- [x] `configure_reflection_capture_resolution`, `configure_capture_offset`
- [x] `recapture_scene`
- [x] `create_planar_reflection`
- [x] `configure_planar_reflection` (`settings`: the component's own properties, `ScreenPercentage` 1 to 200 among them)
- [x] `configure_ssr_settings`
- [x] `configure_lumen_reflection_settings`

### 29.5 Post Processing
- [x] `create_post_process_volume`
- [x] `add_post_process_volume`
- [x] `configure_pp_blend` (infinite_unbound, weight)
- [x] Color Grading: `set_pp_white_balance`, `set_pp_color_grading`, `set_pp_lut`, saturation, contrast, gamma, gain, offset
- [x] `configure_tonemapper`, `set_tonemapper_type`
- [x] Bloom: `configure_bloom`, `set_bloom_intensity`, `set_bloom_threshold`, `configure_lens_flare`
- [x] DOF: `configure_dof`, `set_dof_method`, `set_focal_distance`, `set_aperture`, `configure_bokeh`
- [x] Motion Blur: `configure_motion_blur`, `set_motion_blur_amount`, `set_motion_blur_max`
- [x] Exposure: `configure_exposure`, `set_exposure_method`, `set_exposure_compensation`, `set_exposure_min_max`
- [x] AO: `configure_ssao`, `configure_gtao`
- [x] Effects: `configure_vignette`, `configure_chromatic_aberration`, `configure_grain`, `configure_screen_percentage`

### 29.6 Scene Capture
- [x] `create_scene_capture_2d`, `create_scene_capture_cube`
- [x] `configure_capture_resolution`, `configure_capture_source`
- [x] `create_render_target`
- [x] `assign_render_target`
- [x] `capture_scene`

</details>

<a id="phase-30"></a>
## Phase 30: Cinematics & Media (Complete)

**Goal**: Complete sequencer and media capabilities.<br>
**Tool**: `manage_sequence` expanded with movie-render and media actions.<br>
**Status**: Complete. The expanded cinematic, Movie Render Queue, media, take-recorder, and replay surface is documented and catalog-backed through `manage_sequence` (TypeScript schemas, native C++ handlers, native `/mcp` metadata), with a recorded live headless Unreal acceptance run. Acceptance includes real one-frame MRQ output over both WebSocket and native `/mcp`, file-backed media playback, Take Recorder, and direct stdio PIE replay recording/playback/killcam. The historical UE 5.7 run also exercised allowlisted loopback HTTP media before network-backed media was disabled because redirect destinations cannot be pinned by the Unreal media backend. MRQ timeouts request deferred editor-safe cancellation, wait for executor settlement within a bounded cancellation window, and report whether rendering is still active without using unsafe same-stack PIE teardown. The live suites stop a take with `stop_recording` and delete their `/Game` test folder, the recorded sequence with it; the files a render or a replay writes under `Saved/` stay on disk. The recorded live acceptance run covers UE 5.7.4 only; UE 5.0-5.9 remain source-compatibility targets until separately compiled and tested.

**New since 0.6.0:** `manage_sequence` `compile_coverage` (camera setups and cuts under the continuity rules), `compile_camera_path` and `audit_camera_path` (one-take moves), `audit_sequence`, `verify_replay` and `fix_replay_coverage`; `create_render_job` can compile a Movie Render Graph.

<details>
<summary><b>The list</b>: all 30 ticked</summary>

### 30.1 Sequencer (Expanded)
- [x] `create_master_sequence`
- [x] `add_subsequence`
- [x] `add_shot_track`, `configure_shot_settings`
- [x] `create_cine_camera_actor`
- [x] `configure_camera_settings` (filmback, lens, focus)
- [x] `add_camera_cut_track`, `add_camera_shake_track`
- [x] `configure_camera_rig_rail`, `configure_camera_rig_crane`
- [x] Additional tracks: `add_fade_track`, `add_level_visibility_track`, `add_material_parameter_track`, `add_particle_track`, `add_skeletal_animation_track`, `add_transform_track`, `add_event_track`, `add_property_track`

### 30.2 Movie Render Queue
- [x] `create_render_job`
- [x] `configure_output_settings`
- [x] `add_render_pass` (beauty, depth, normal, motion_vector, object_id, custom_stencil)
- [x] `configure_anti_aliasing` (spatial, temporal)
- [x] `configure_console_variables`
- [x] `configure_burn_ins`
- [x] `queue_render`, `start_render`

### 30.3 Media Framework
- [x] `create_media_player`
- [x] `create_media_source` (file, image_sequence, platform; a network stream is refused)
- [x] `create_media_texture`
- [x] `create_media_sound_component`
- [x] `create_media_playlist`
- [x] `play_media`, `pause_media`, `seek_media`

### 30.4 Take Recorder
- [x] `create_take_recorder_panel`
- [x] `configure_take_sources`
- [x] `start_recording`, `stop_recording`
- [x] `configure_recorded_tracks`

### 30.5 Demo/Replay System
- [x] `start_demo_recording`, `stop_demo_recording`
- [x] `configure_demo_settings`
- [x] `play_demo`, `pause_demo`, `seek_demo`
- [x] `set_demo_playback_speed`
- [x] `configure_killcam_duration`, `start_killcam`

> **Roadmap naming note**: In Phases 31-48, `manage_*` names are capability-family placeholders unless they already match one of the current 23 internal canonical parent tools.

</details>

<a id="phase-31"></a>
## Phase 31: Data & Persistence (Partial)

**Goal**: Complete data management and save systems.<br>
**Tools**: Planned data, save, gameplay-tag, and config capability families; current project-setting baseline lives on `system_control`.<br>
**Status**: `get_project_settings` and `set_project_setting` (`system_control`) and the data-table family are documented and catalog-backed. `create_data_asset` (`manage_asset`, any DataAsset class) is catalog-backed since 0.6.1. Primary data assets, save slots, gameplay tags, and expanded config hierarchy actions remain planned. The capabilities named under **New since 0.6.0** cover parts of it under their own names; the checklist below still names the planned surface.

**New since 0.6.0:** `manage_asset create_data_asset` (any DataAsset class); `system_control compile_save_system`, `audit_save_system` and `audit_save_games` (versioned saves written as Blueprints, then checked); `manage_gas register_gameplay_tags`; data registries over data tables (`manage_asset` `create_data_registry`, `get_data_registry`, `list_data_registries`); the project's budget manifest, `enginewire.manifest.json` (`system_control get_budgets`, `set_budgets`, `audit_budgets`, `allocate_budgets`).

<details>
<summary><b>The list</b>: 3 of 22 ticked</summary>

### 31.1 Data Assets
- [x] `create_data_asset` (`manage_asset`, any DataAsset class)
- [ ] `create_primary_data_asset`
- [x] `create_data_table`, `add_data_table_row`, `update_data_table_row`, `delete_data_table_row`
      — all four remain separately callable as `manage_asset` `{tool, action}` pairs; what folds them is the
      *record* layer, not the action layer:
      - `manage_asset.create_data_table`, `manage_asset.add_data_table_row`, `manage_asset.update_data_table_row`
        dispatch from the canonical id `datatable.edit_data_table`, selected by `edit`
        (`create` | `create_row_struct` | `add_row` | `update_row` | `import_rows` | `set_row_struct` |
        `set_struct_as_row_struct`)
      - `manage_asset.delete_data_table_row` and `manage_asset.clear_data_table_rows` dispatch from the canonical
        id `datatable.delete_data_table_row`, selected by `deleteScope` (`row` | `all`, default `row`)
- [ ] `import_data_table_csv`, `export_data_table_csv`
- [ ] `create_curve_table`, `create_curve_float`, `create_curve_linear_color`

### 31.2 Save System
- [ ] `create_save_game_class`
- [ ] `add_save_variable`
- [ ] `save_game_to_slot`, `load_game_from_slot`
- [ ] `delete_save_slot`, `check_save_slot_exists`
- [ ] `get_save_slot_names`
- [ ] `configure_async_save_load`

### 31.3 Gameplay Tags
- [ ] `create_gameplay_tag`
- [ ] `create_tag_container`
- [ ] `add_tag_to_container`, `remove_tag_from_container`
- [ ] `check_tag_match`
- [ ] `register_native_tag`
- [ ] `create_tag_table`

### 31.4 Config System
- [x] `get_project_settings`, `set_project_setting`
- [ ] `read_config_value`, `write_config_value`
- [ ] `get_section`, `create_config_section`
- [ ] `flush_config`, `reload_config`
- [ ] `get_config_hierarchy`

</details>

<a id="phase-32"></a>
## Phase 32: Build & Deployment (Partial)

**Goal**: Complete build pipeline and packaging.<br>
**Tool**: `system_control` for current `run_ubt`; expanded build/deployment capability remains planned.<br>
**Status**: Baseline UBT execution (`system_control.run_build`), project packaging (`system_control.package_project` / `package_status` / `launch_build`), asset validation (`system_control.validate_assets`) and plugin enable/disable/list (`system_control.list_plugins` / `enable_plugin` / `disable_plugin`) are documented and catalog-backed. `get_plugin_info` (`system_control`: one plugin's descriptor, enabled state, modules, dependencies and dependents) is catalog-backed since 0.6.1. Cooking, platform signing, chunking, build-target and settings authoring, and encryption/compression remain planned. The ticked `run_ubt` line is the legacy spelling of `run_build`; there is no separate `run_ubt` capability. The capabilities named under **New since 0.6.0** cover parts of it under their own names; the checklist below still names the planned surface.

**New since 0.6.0:** `system_control audit_ship_readiness` (mobile, console, XR, WebGPU), `verify_platform` (materials compiled for each targeted shader platform), `bundle_pipeline_cache`, `remove_build_output`, `verify_build_distribution` (UBA and Horde), `make_ugc_pack` and `verify_ugc_pack`; `manage_networking make_hotfix` and `verify_hotfix`.

<details>
<summary><b>The list</b>: 7 of 25 ticked</summary>

### 32.1 Build Pipeline
- [x] `run_ubt` (baseline)
- [x] `run_ubt` (expanded; `system_control.run_build`)
- [ ] `generate_project_files`
- [ ] `compile_shaders`
- [ ] `cook_content` (platform)
- [x] `package_project` (platform; `system_control.package_project`, with `package_status` and `launch_build`
      for the async side)
- [ ] `configure_build_settings`
- [ ] `create_build_target`

### 32.2 Platform Builds
- [ ] `configure_windows_build`
- [ ] `configure_linux_build`
- [ ] `configure_mac_build`
- [ ] `configure_ios_build`, `configure_ios_signing` (provisioning profile, bundle ID)
- [ ] `configure_android_build`, `configure_android_signing` (keystore, package name)

> **Note**: Console builds (PlayStation, Xbox, Switch) require external SDK installation and platform portal registration BEFORE the project can be opened. Once SDKs are installed, MCP can configure build settings within the project.

### 32.3 Asset Management
- [x] `validate_assets`
- [ ] `audit_assets`
- [ ] `size_map_analysis`
- [ ] `reference_viewer`
- [ ] `configure_chunking`
- [ ] `create_pak_file`
- [ ] `configure_asset_encryption`
- [ ] `configure_compression`

### 32.4 Plugins
- [x] `list_plugins` (`system_control.list_plugins`)
- [x] `enable_plugin`, `disable_plugin` (the `system_control` plugin management family)
- [x] `get_plugin_status` (`system_control.get_plugin_info`)
- [ ] `configure_plugin_settings`

</details>

<a id="phase-33"></a>
## Phase 33: Testing & Quality (Partial)

**Goal**: Complete testing and profiling infrastructure.<br>
**Tools**: `system_control` for current baseline testing/profiling/validation; expanded test/profiling/validation actions are planned.<br>
**Status**: `run_tests`, `validate_assets`, and the Unreal Insights trace workflow are implemented on `system_control`. The checklist below tracks the broader named action surface still planned unless marked complete. The capabilities named under **New since 0.6.0** cover parts of it under their own names; the checklist below still names the planned surface.

**New since 0.6.0:** play tests kept from `options.expect` (`control_editor run_play_tests`, `list_play_tests`, `delete_play_test`; each also the Automation test `EngineWire.Generated.<id>`), `control_editor start_video_capture` and its stop and status, `manage_ai run_bot_playtest`, `system_control read_profile` and `analyze_crashes`, `inspect capture_look`, `diff_look` and `compare_images` (FLIP), `system_control reprove` and `query_result` (questions about a list too long for one reply), and an audit or verifier beside most compilers (over a hundred `audit_*`, `verify_*` and `test_*` capabilities).

<details>
<summary><b>The list</b>: 12 of 31 ticked</summary>

### 33.1 Automation Testing
- [x] `run_tests`
- [ ] `create_functional_test`
- [ ] `create_automation_test`
- [ ] `run_automation_tests`
- [ ] `get_test_results`
- [ ] `create_test_level`
- [ ] `configure_test_settings`
- [ ] `run_gauntlet_test`

### 33.2 Profiling
- [x] `start_session`
- [x] `start_unreal_insights`
- [x] `capture_insights_trace`
- [x] `get_trace_status`
- [x] `pause_session`
- [x] `resume_session`
- [x] `stop_session`
- [x] `write_snapshot`
- [x] `send_snapshot`
- [x] `analyze_trace`
- [ ] `start_memory_report`
- [ ] `start_network_profiler`
- [ ] `enable_visual_logger`
- [ ] `add_visual_log_entry`
- [ ] `enable_gameplay_debugger`
- [ ] `configure_stat_commands`

### 33.3 Validation
- [x] `validate_assets`
- [ ] `create_asset_validator`
- [ ] `run_data_validation`
- [ ] `check_for_errors`
- [ ] `fix_redirectors`
- [ ] `check_map_errors`
- [ ] `validate_blueprints`

</details>

<a id="phase-34"></a>
## Phase 34: Editor Utilities (Partial)

**Goal**: Complete editor automation.<br>
**Tools**: `control_editor` for viewport/mode configuration and the Epic Toolset Registry, `inspect` for the selection read, `control_actor` for actor groups, `animation_physics` for physical materials and `manage_blueprint` for implementing an interface; the rest of this phase is planned and has no parent tool.<br>
**Status**: Only the ticked items below (34.1 `set_editor_mode`, 34.3 `get_selected_actors` and `group_actors`, 34.5 `create_physical_material`, 34.8 `implement_interface`, 34.9 toolsets) are documented and catalog-backed. Everything unticked in 34.1-34.8 is planned. The capabilities named under **New since 0.6.0** cover parts of it under their own names; the checklist below still names the planned surface.

**New since 0.6.0:** agents sharing one editor: `system_control lease`, `agent_changes`, `rollback_agent` and `branch`; `manage_asset acquire_asset_locks`, `verify_asset_locks` and `release_asset_locks` (source control, all or none), `preflight_submit`; whole-project audits in Datalog (`manage_asset audit_project`). Actors: `control_actor` `align_actors`, `distribute_actors`, `snap_to_grid`, `lock_actors`, `randomize_transforms`, `replace_actors`, `learn_layout_style`, `suggest_companions`. Plugins and code: `system_control` `create_plugin`, `remove_plugin`, `list_game_features`, `set_game_feature_active`, `list_cpp_classes`, `read_cpp_class`, `edit_cpp_class`, `remove_cpp_class`. The record of what was done: `read_ledger`, `verify_ledger`, `prove_ledger`, `mine_write_contracts`, `list_write_contracts`. The editor itself: `control_editor` `read_editor_ui`, `set_selected_actors`, `epic_mcp_status`; `inspect` `query_world`, `describe_engine_roles`, `get_console_variables`. Working state: `system_control` `snapshot_objects`, `check_reload`, `read_output_file`, `propose_recipe`, `list_capability_gaps`, `fit_frame_budget`, `texture_residency`, `set_project_thumbnail`. The server: `manage_tools` `get_playbook`, `cancel_task`, `list_extensions`, consent windows (`list_consent_windows`, `revoke_consent_window`) and remote access for cloud AI apps (`get_remote_access`, `create_connect_link`, `list_remote_apps`, `revoke_remote_app`).

<details>
<summary><b>The list</b>: 7 of 49 ticked</summary>

### 34.1 Editor Modes
- [x] `set_editor_mode` (`EM_Default`, `EM_Placement`, `EM_Landscape`, `EM_Foliage`, `EM_MeshPaint` or any registered mode id; `control_editor.configure_viewport` setting `editor_mode`)
- [ ] `configure_editor_preferences`
- [ ] `set_grid_settings`, `set_snap_settings`
- [ ] `manage_editor_layouts`
- [ ] `create_custom_editor_mode`

### 34.2 Content Browser
- [ ] `set_view_settings`
- [ ] `navigate_to_path`
- [ ] `sync_to_asset`
- [ ] `create_collection`, `add_to_collection`
- [ ] `set_asset_color`
- [ ] `show_in_explorer`

### 34.3 Selection
- [ ] `select_actor`
- [ ] `select_actors_by_class`
- [ ] `select_actors_by_tag`
- [ ] `select_actors_in_volume`
- [ ] `deselect_all`
- [x] `get_selected_actors` (`inspect.get_editor_state`)
- [x] `group_actors`, `ungroup_actors` (`control_actor.group_actors`, `op: group` or `ungroup`)

### 34.4 Collision
- [ ] `create_collision_channel`
- [ ] `create_collision_profile`
- [ ] `configure_channel_responses`
- [ ] `configure_object_type`
- [ ] `configure_trace_channel`
- [ ] `set_actor_collision_profile`
- [ ] `set_component_collision_profile`

### 34.5 Physics Materials
- [x] `create_physical_material` (`animation_physics`)
- [ ] `set_friction`, `set_restitution`, `set_density`
- [ ] `configure_surface_type`
- [ ] `assign_physical_material`

### 34.6 Subsystems
- [ ] `create_game_instance_subsystem`
- [ ] `create_world_subsystem`
- [ ] `create_local_player_subsystem`
- [ ] `create_engine_subsystem`
- [ ] `configure_subsystem_tick`

### 34.7 Async & Timers
- [ ] `set_timer`, `clear_timer`, `pause_timer`
- [ ] `create_latent_action`
- [ ] `create_async_action`
- [ ] `create_gameplay_task`
- [ ] `configure_task_priority`

### 34.8 Delegates & Interfaces
- [ ] `create_event_dispatcher`
- [ ] `bind_to_event`, `unbind_from_event`
- [ ] `broadcast_event`
- [ ] `create_delegate`, `bind_delegate`
- [ ] `create_blueprint_interface`
- [ ] `add_interface_function`
- [x] `implement_interface` (`manage_blueprint`)
- [ ] `call_interface_function`

### 34.9 Epic Editor Toolsets (UE 5.8)
- [x] `list_editor_toolsets`, `call_editor_tool`: Epic's Toolset Registry behind this gateway's scopes and consent (`control_editor`)
- [x] `call_editor_tool_destructive`: tools named for deleting or resetting, under the destructive scope and elevated consent (script, console and `ConfigSettingsToolset` tools are never called)

> **Note**: 34.1, 34.3, 34.5, 34.8 and 34.9 are the subsections of Phase 34 with any shipped surface. 34.2, 34.4, 34.6 and 34.7 have no parent tool and no callable actions today.

</details>

<a id="phase-35"></a>
## Phase 35: Additional Gameplay Systems (Partial)

**Goal**: Common gameplay patterns and systems.<br>
**Status**: Mostly planned. HLOD layer creation/configuration is already seeded through `manage_level_structure.configure_hlod_layer`. The capabilities named under **New since 0.6.0** cover parts of it under their own names; the checklist below still names the planned surface.

**New since 0.6.0:** `manage_sequence verify_photo_mode`; `manage_ai verify_quests` and `manage_interaction verify_dialogue`; `manage_asset audit_localization`; `manage_level_structure build_hlods`; `manage_blueprint compile_wanted_system`, `manage_ai compile_stealth` and `compile_companion`, each with its audit; `manage_blueprint compile_digital_twin` and `audit_digital_twin` (level actors that follow live MQTT data).

<details>
<summary><b>The list</b>: 1 of 53 ticked</summary>

### 35.1 Targeting System
- [ ] `create_targeting_component`
- [ ] `configure_lock_on_target`
- [ ] `set_target_priority`
- [ ] `configure_target_switching`
- [ ] `configure_soft_lock`
- [ ] `configure_aim_assist`

### 35.2 Checkpoint System
- [ ] `create_checkpoint_actor`
- [ ] `configure_checkpoint_data`
- [ ] `save_checkpoint`, `load_checkpoint`
- [ ] `configure_checkpoint_respawn`

### 35.3 Objective System
- [ ] `create_objective`
- [ ] `set_objective_state` (locked, active, completed, failed)
- [ ] `configure_objective_markers`
- [ ] `create_objective_tracker_widget`
- [ ] `configure_objective_progression`

### 35.4 World Markers/Ping System
- [ ] `create_world_marker`
- [ ] `create_ping_system`
- [ ] `configure_marker_widget`
- [ ] `configure_marker_3d_2d`
- [ ] `configure_marker_distance`
- [ ] `configure_marker_occlusion`

### 35.5 Photo Mode
- [ ] `enable_photo_mode`
- [ ] `configure_photo_mode_camera`
- [ ] `configure_photo_mode_filters`
- [ ] `configure_photo_mode_poses`
- [ ] `take_photo_mode_screenshot`
- [ ] `configure_photo_mode_ui`

### 35.6 Quest/Dialogue System
- [ ] `create_quest_data_asset`
- [ ] `create_quest_manager`
- [ ] `start_quest`, `complete_quest_objective`, `track_quest`
- [ ] `create_dialogue_tree`
- [ ] `add_dialogue_node`, `add_dialogue_choice`
- [ ] `configure_dialogue_conditions`
- [ ] `play_dialogue`

### 35.7 Instancing & HLOD
- [ ] `create_instanced_static_mesh_component`
- [ ] `create_hierarchical_instanced_static_mesh`
- [ ] `add_instance`, `remove_instance`, `update_instance_transform`
- [ ] `configure_instance_culling`, `configure_instance_lod`
- [x] `configure_hlod_layer` (creates and configures HLOD layer assets)
- [ ] `configure_hlod_settings`
- [ ] `add_actors_to_hlod`, `build_hlod`
- [ ] `configure_hlod_transition`

### 35.8 Localization
- [ ] `create_string_table`
- [ ] `add_string_entry`
- [ ] `configure_localization_target`
- [ ] `import_localization`, `export_localization`
- [ ] `set_culture`
- [ ] `get_localized_string`

### 35.9 Scalability
- [ ] `create_device_profile`
- [ ] `configure_scalability_group`
- [ ] `set_cvar_for_profile`
- [ ] `configure_platform_settings`
- [ ] `set_quality_level`

</details>

# Plugin Integration Phases

<a id="phase-36"></a>
## Phase 36: Character & Avatar Plugins (Partial)

**New since 0.6.0:** `animation_physics` `make_groom`, `bind_groom`, `verify_groom` (Groom); `make_customizable_object`, `verify_customizable_object` (Mutable); `compile_rig_profile`, `process_face_performance`, `verify_rig_performance` (RigLogic and MetaHuman DNA); `manage_character audit_metahuman`.

<details>
<summary><b>The list</b>: 20 items, none ticked</summary>

### 36.1 MetaHuman
- [ ] `import_metahuman`, `list_available_metahumans`, `spawn_metahuman_actor`
- [ ] `configure_metahuman_component`, `set_lod_settings`, `configure_body_type`
- [ ] Face: `get_face_parameters`, `set_face_parameter`, `set_skin_tone`, `set_eye_color`, `set_hair_style`, `set_hair_color`, `set_eyebrow_style`, `set_teeth_configuration`, `set_makeup`
- [ ] Body: `set_body_proportions`, `set_body_type`, `set_height`
- [ ] DNA/Rig: `export_metahuman_dna`, `create_custom_rig_logic`, `configure_control_rig_for_metahuman`
- [ ] LOD: `configure_metahuman_lod_bias`, `enable_disable_features_for_performance`

### 36.2 Ready Player Me
- [ ] `load_avatar_from_url`, `load_avatar_from_glb`
- [ ] `configure_avatar_component`
- [ ] `setup_avatar_skeleton_mapping`
- [ ] `apply_avatar_to_character`
- [ ] `configure_avatar_lod`

### 36.3 Mutable (Character Customization)
- [ ] `create_customizable_object`, `add_component_mesh`, `add_component_parameter`
- [ ] `create_customizable_instance`
- [ ] `set_int_parameter`, `set_float_parameter`, `set_color_parameter`, `set_projector_parameter`
- [ ] `update_skeletal_mesh`
- [ ] `bake_customizable_instance`, `configure_bake_settings`

### 36.4 Groom/Hair System
- [ ] `create_groom_asset`, `import_groom` (alembic, cache), `configure_groom_lod`
- [ ] `create_groom_binding`, `bind_groom_to_skeletal_mesh`
- [ ] `configure_hair_simulation`, `set_hair_stiffness`, `set_hair_damping`, `configure_hair_collision`
- [ ] `configure_hair_material`, `set_hair_color`, `set_hair_roughness`

</details>

<a id="phase-37"></a>
## Phase 37: Asset & Content Plugins (Partial)

**New since 0.6.0:** `manage_asset verify_usd`, `open_usd_stage` and `sync_usd_stage` (USD bridge plugins); `audit_import` and `clean_import` (what an import left wrong, and its repair).

<details>
<summary><b>The list</b>: 8 of 43 ticked</summary>

### 37.1 Quixel Bridge / Megascans / Fab

Content ingestion, built generically rather than per-marketplace. Two distinct
paths exist and they are **not** equivalent:

- **Bridge / Megascans content sources** (`list_content_sources`,
  `migrate_assets`) deliver existing Unreal packages (`.uasset`), so bringing one
  in is a package copy plus an asset-registry scan. The requirement is that the
  packages be editor-compatible with the running engine version — the `.uasset`
  extension alone does not imply they were cooked for a particular target. The
  same operation also covers engine templates and plugin content, which is why
  these are not Megascans-specific actions.
- **Fab adds** (`add_fab_asset_to_project`, `asset.import_marketplace_asset`)
  run Fab's own import workflow. That workflow can import **source formats —
  FBX and glTF/GLB**, plus OBJ and USDZ — as well as Unreal packages, so the
  listing's format decides the path.

Limitations that survive both paths: no USD stage authoring (37.3 is planned),
no Alembic/groom, no `.pak` creation or chunking, post-import tuning
(`configure_import_settings`, `set_lod_generation`, `configure_nanite_import`)
is planned, MetaHuman listings are refused, and the
Fab HTTP endpoints used are Epic's private `/i/` namespace — observed directly
but not a published contract, so they can change without notice.

- [x] `asset.list_content_sources` — enumerate engine templates, engine/plugin
      content, and downloaded Bridge/Fab packs, with optional package counts.
      Root tokens: `engineTemplates`, `engineFeaturePacks`, `engineContent`,
      `enginePlugins`, `megascansLibrary`, `projectContent`, `projectPlugins`.
- [x] `asset.migrate_assets` — copy a source tree into `/Game` preserving the
      package layout (the only arrangement that keeps stored `/Game/...`
      references resolvable) and scan it into the asset registry. `dryRun`
      previews; `maxPackages` caps the blast radius.
- [x] `system_control.list_plugins` / `enable_plugin` / `disable_plugin` —
      migrated content usually depends on a plugin that is installed but off
      (ChaosVehicles for the vehicle template, Bridge for Megascans).

Fab's internal HTTP API, captured from the plugin's own CEF web view with
`-cefdebug=9222` + Chrome DevTools. These are Epic's private endpoints, not a
published contract — they can change without notice — but they were observed
directly rather than guessed, and the `/i/` namespace is what the Fab tab itself
calls:

```
GET /i/listings/search?channels=unreal-engine&seller=...   public catalog search
GET /i/listings/{listingId}                                listing detail
GET /i/listings/{listingId}/asset-formats/unreal-engine    per-engine format + distribution
GET /i/listings/{listingId}/asset-formats/gltf             same, other format
GET /i/users/me/listings-states?listing_ids=...            batch entitlement (account-scoped)
GET /i/listings/prices-infos?offer_ids=...                 batch pricing
GET /i/unreal-engine/versions                              engine compatibility matrix
GET /e/accounts/{EpicAccountId}/ue/library                 owned library (TEDS sync uses this)
```

The full chain, every step observed in the plugin's own CEF traffic:

```
GET  /i/listings/search?q=&is_free=&channels=&asset_formats=   catalog search
POST /i/listings/{listingId}/add-to-library                    entitlement (multipart offer_id)
GET  /i/listings/{id}/asset-formats/{fmt}/files/{fileId}/download-info?platform=Windows
                                                               -> signed URL
     FFabDownloadRequest(assetId, signedUrl, dest)             exported, FAB_API
     Fab import workflow -> /Game/Fab/...                      verified: mesh+material+3 textures
```

Contract note for when this is wired: `download_fab_asset` must stop taking a
`downloadUrl`. A signed URL is transient, authentication-derived material, and
nothing above the plugin should ever hold one — the caller passes identifiers and
URL resolution happens internally. The intended public shape collapses to
`add_to_project(listingId, destination)`, with entitlement check, format
selection, file selection, resolution, download and import all internal.

Keep those as separate internal operations (search / get-listing /
ensure-entitlement / resolve-download / download / import / wait-for-assets)
rather than one function shaped around the first asset that worked. Multiple
formats, multiple files, Marketplace packs, engine-version variants, Quixel
quality tiers, already-entitled assets and expired URLs all diverge inside that
sequence.

Open question: whether an EOS bearer (`EOS_Auth_CopyUserAuthToken`, proven working
for the library sync) authenticates the `/i/` namespace, or whether it needs the
CEF session cookie. That single answer decides whether catalog search and
download become automatable or stay UI-owned.

Next — browsing and downloading, via the Fab plugin's own API. An earlier note
here claimed these needed an MCP-side network client and credentials; that was
wrong. The `Fab` engine plugin already handles sign-in (`FabAuthentication.h`)
and downloading, and exposes `FFabAssetsCache::GetCacheLocation()`,
`GetCachedAssets()`, `GetCachedFile()` and `IsCached()` as public `FAB_API`,
plus `FabDownloader.h` and `FabWorkflowFactory` for the import path. Surfacing
the Fab library is therefore the same kind of read the Content Browser already
does against an authenticated plugin — no credential handling here at all:

- [x] `list_fab_library` / `search_fab_listings` (`asset.query_marketplace`), with `get_fab_listing_details`, `list_fab_downloads`
      owned-listing set; requires a `Fab` module dependency (the `fabLibrary`
      source root already reads its cache directory without one)
- [x] `download_fab_asset` (`asset.import_marketplace_asset`): the add answers when Fab accepts the download; `get_fab_import_status` reports progress and `cancel_fab_import` stops it
- [x] `add_fab_asset_to_project`: runs Fab's own workflow (Megascans quality tiers, packs), then saves and optionally relocates and renames what landed (MetaHuman listings are refused)
      instead of a raw package copy, so the listing's import settings apply
- [ ] `connect_to_bridge`, `filter_by_category`, `filter_by_biome`

Post-import tuning of migrated content. The two ticked actions are already
there; the rest is still open, and genuinely useful:

- [x] `set_material_blend_mode` (`manage_asset.set_blend_mode`), `configure_virtual_texture` (`manage_asset.configure_virtual_texture`)
- [ ] `configure_import_settings`, `set_lod_generation`, `configure_nanite_import`

### 37.2 Interchange Framework
- [ ] `create_interchange_pipeline`, `add_pipeline_step`, `configure_pipeline_settings`
- [ ] `register_custom_translator`, `configure_translator_settings`
- [ ] `import_with_interchange`, `configure_import_asset_type`, `set_reimport_strategy`
- [ ] `import_fbx_interchange`, `import_gltf_interchange`, `import_usd_interchange`, `import_obj_interchange`

### 37.3 USD
- [x] Stage: `open_usd_stage` (`manage_asset`, through the `EngineWireUSDStage` bridge, with `sync_usd_stage`)
- [ ] Stage: `create_usd_stage`, `save_usd_stage`, `close_usd_stage`
- [ ] Prims: `create_usd_prim`, `set_prim_transform`, `set_prim_attribute`, `add_prim_reference`, `add_prim_payload`
- [ ] Layers: `create_usd_layer`, `add_sublayer`, `set_edit_target`, `mute_layer`
- [ ] Export: `export_level_to_usd`, `export_actors_to_usd`, `configure_usd_export_options`
- [ ] Import: `import_usd_to_level`, `configure_usd_import_options`, `import_usd_animations`
- [ ] Live: `enable_usd_live_edit`, `configure_usd_sync`

### 37.4 Alembic
- [ ] `import_alembic_file`, `configure_alembic_import` (geometry, groom, animation)
- [ ] `set_alembic_sampling`, `set_alembic_frame_range`
- [ ] `create_geometry_cache_track`, `configure_cache_playback`
- [ ] `import_alembic_groom`, `bind_groom_to_mesh`

### 37.5 glTF
- [ ] `import_gltf`, `import_glb`, `configure_gltf_import_options`, `set_gltf_material_import`
- [ ] `export_to_gltf`, `export_to_glb`, `configure_gltf_export_options`, `set_draco_compression`

### 37.6 Substance Plugin
- [ ] `import_sbsar_file`, `create_substance_graph_instance`
- [ ] `get_substance_parameters`, `set_substance_parameter`, `randomize_substance_seed`
- [ ] `render_substance_textures`, `configure_output_size`, `export_substance_outputs`
- [ ] `create_material_from_substance`, `update_substance_material`

### 37.7 Houdini Engine
- [ ] `import_hda`, `instantiate_hda`, `list_hda_parameters`
- [ ] Parameters: `set_hda_float_parameter`, `set_hda_int_parameter`, `set_hda_string_parameter`, `set_hda_toggle_parameter`, `set_hda_ramp_parameter`
- [ ] Input: `set_hda_geometry_input`, `set_hda_curve_input`, `set_hda_world_input`
- [ ] Cooking: `cook_hda`, `recook_hda`, `configure_cook_options`
- [ ] Output: `get_hda_output_meshes`, `get_hda_output_instances`, `bake_hda_to_actors`, `bake_hda_to_blueprint`
- [ ] Sessions: `start_houdini_session`, `stop_houdini_session`, `configure_session_type`

### 37.8 SpeedTree
- [ ] `import_speedtree_model`, `configure_speedtree_import`
- [ ] `configure_speedtree_wind`, `set_wind_parameters`
- [ ] `configure_speedtree_lod`, `set_billboard_settings`
- [ ] `configure_speedtree_material`, `set_subsurface_color`

### 37.9 Datasmith/CAD
- [ ] `import_datasmith_file`, `configure_datasmith_options`
- [ ] `import_cad_file`, `configure_tessellation`
- [ ] `import_revit`, `import_sketchup`

</details>

<a id="phase-38"></a>
## Phase 38: Audio Middleware Plugins (Planned)

<details>
<summary><b>The list</b>: 18 items, none ticked</summary>

### 38.1 Wwise
- [ ] Project: `connect_wwise_project`, `refresh_wwise_project`, `generate_sound_banks`
- [ ] Events: `list_wwise_events`, `post_wwise_event`, `post_wwise_event_at_location`, `post_wwise_event_attached`, `stop_wwise_event`
- [ ] Game Syncs: `set_rtpc_value`, `set_wwise_switch`, `set_wwise_state`, `post_wwise_trigger`
- [ ] Spatial: `create_ak_spatial_audio_volume`, `configure_room`, `configure_portal`, `set_room_reverb`, `configure_geometry`
- [ ] Components: `add_ak_component`, `configure_ak_component`, `set_ak_listener`
- [ ] Environment: `set_ak_environment`, `add_ak_reverb_volume`
- [ ] Banks: `load_soundbank`, `unload_soundbank`, `configure_auto_load`
- [ ] Profiling: `start_wwise_profiler_capture`, `stop_wwise_profiler_capture`

### 38.2 FMOD
- [ ] Project: `connect_fmod_project`, `refresh_fmod_banks`
- [ ] Events: `list_fmod_events`, `play_fmod_event`, `play_fmod_event_at_location`, `play_fmod_event_attached`, `stop_fmod_event`, `stop_all_fmod_events`
- [ ] Parameters: `set_fmod_global_parameter`, `set_fmod_event_parameter`, `get_fmod_parameter_value`
- [ ] Snapshots: `start_fmod_snapshot`, `stop_fmod_snapshot`
- [ ] Buses: `set_fmod_bus_volume`, `set_fmod_bus_paused`, `set_fmod_bus_muted`, `set_fmod_vca_volume`
- [ ] Banks: `load_fmod_bank`, `unload_fmod_bank`, `get_bank_loading_state`
- [ ] Components: `add_fmod_audio_component`, `configure_fmod_component`

### 38.3 Bink Video
- [ ] `create_bink_media_player`, `open_bink_video`
- [ ] `play_bink`, `pause_bink`, `stop_bink`, `seek_bink`
- [ ] `set_bink_loop`, `set_bink_audio_tracks`, `configure_bink_texture`

</details>

<a id="phase-39"></a>
## Phase 39: Motion Capture & Live Link Plugins (Partial)

**New since 0.6.0:** `manage_sequence` `bind_live_link_subject`, `verify_live_link` (Live Link); `animation_physics process_face_performance` (a MetaHuman Performance from a sound wave, through MetaHuman Animator's audio pipeline).

<details>
<summary><b>The list</b>: 20 items, none ticked</summary>

### 39.1 Live Link (Core)
- [ ] Sources: `add_livelink_source`, `remove_livelink_source`, `list_livelink_sources`, `configure_livelink_source`
- [ ] Presets: `create_livelink_preset`, `apply_livelink_preset`, `save_livelink_preset`
- [ ] Subjects: `list_livelink_subjects`, `get_subject_data`, `set_subject_enabled`, `configure_subject_settings`
- [ ] Roles: `set_livelink_role`, `configure_role_mapping`
- [ ] Retargeting: `create_livelink_retarget_asset`, `configure_retarget_bones`
- [ ] Timecode: `configure_livelink_timecode`, `synchronize_livelink_sources`

### 39.2 Live Link Face (iOS)
- [ ] `configure_livelink_face_source`, `set_face_source_ip`
- [ ] `configure_arkit_blendshape_mapping`, `map_blendshape_to_morph`
- [ ] `configure_head_rotation_mapping`, `configure_eye_tracking_mapping`
- [ ] `set_neutral_pose`, `configure_sensitivity_multiplier`

### 39.3 OptiTrack (Motive)
- [ ] `connect_optitrack_server`, `configure_optitrack_settings`
- [ ] `set_bone_naming_convention`, `configure_skeleton_mapping`, `configure_rigid_body_tracking`
- [ ] `list_optitrack_skeletons`, `list_optitrack_rigid_bodies`, `assign_optitrack_to_actor`

### 39.4 Vicon
- [ ] `connect_vicon_datastream`, `configure_vicon_settings`
- [ ] `list_vicon_subjects`, `get_vicon_subject_data`, `configure_vicon_retargeting`

### 39.5 Rokoko
- [ ] `connect_rokoko_studio`, `configure_rokoko_settings`
- [ ] `list_rokoko_actors`, `assign_rokoko_to_character`, `configure_rokoko_mapping`
- [ ] Props: `list_rokoko_props`, `assign_rokoko_prop`
- [ ] Face: `configure_rokoko_face`, `map_rokoko_blendshapes`

### 39.6 Xsens MVN
- [ ] `connect_xsens_mvn`, `configure_xsens_streaming`, `map_xsens_skeleton`, `assign_xsens_to_character`

</details>

<a id="phase-40"></a>
## Phase 40: Virtual Production Plugins (Partial)

**New since 0.6.0:** `manage_sequence` `make_ndisplay_config`, `verify_ndisplay_config` (nDisplay); `patch_dmx_fixtures`, `verify_dmx_library` (DMX).

<details>
<summary><b>The list</b>: 37 items, none ticked</summary>

### 40.1 nDisplay
- [ ] Cluster: `create_ndisplay_config`, `add_cluster_node`, `configure_cluster_node`, `set_primary_node`
- [ ] Viewports: `create_viewport`, `configure_viewport_region`, `set_viewport_camera`, `configure_viewport_projection`
- [ ] Projection: `set_projection_policy`, `configure_projection_mesh`, `configure_projection_frustum`, `import_mpcdi_file`
- [ ] ICVFX: `create_icvfx_camera`, `configure_inner_frustum`, `configure_outer_region`, `set_chromakey_color`, `configure_distortion_correction`
- [ ] Sync: `configure_genlock`, `configure_frame_sync`, `set_swap_sync_policy`
- [ ] Color: `configure_per_viewport_color_grading`, `set_viewport_ocio_config`
- [ ] Stage: `create_stage_actor`, `configure_stage_geometry`, `configure_light_cards`
- [ ] Runtime: `switch_ndisplay_config`, `set_viewport_enabled`

### 40.2 Composure
- [ ] `create_composure_actor`, `add_composure_layer`, `configure_layer_blend`
- [ ] Elements: `add_cg_layer`, `add_media_layer`, `add_transform_pass`, `add_compositing_pass`
- [ ] Keying: `add_chroma_keyer`, `configure_chroma_key_color`, `configure_key_settings`
- [ ] Transform: `configure_layer_transform`, `add_distortion_correction`
- [ ] Output: `configure_composure_output`, `set_output_resolution`, `enable_output_to_render_target`

### 40.3 OpenColorIO (OCIO)
- [ ] `load_ocio_config`, `set_active_ocio_config`, `list_color_spaces`, `list_displays`, `list_views`
- [ ] `set_working_color_space`, `configure_viewport_display_transform`, `add_color_transform_to_viewport`
- [ ] `set_texture_color_space`, `configure_material_color_space`

### 40.4 Remote Control
- [ ] Presets: `create_remote_control_preset`, `add_property_to_preset`, `add_function_to_preset`, `expose_actor_properties`, `expose_blueprint_functions`
- [ ] Groups: `create_preset_group`, `add_property_to_group`
- [ ] Web: `start_web_remote_control_server`, `configure_web_server`, `set_cors_settings`
- [ ] API: `register_custom_route`, `configure_api_permissions`
- [ ] Bindings: `create_remote_control_binding`, `bind_to_protocol`

### 40.5 DMX
- [ ] Library: `create_dmx_library`, `add_dmx_universe`, `configure_universe_settings`
- [ ] Fixtures: `add_dmx_fixture_type`, `configure_fixture_modes`, `add_fixture_function`, `add_dmx_fixture_patch`
- [ ] Ports: `create_dmx_input_port`, `create_dmx_output_port`, `configure_port_protocol`, `set_port_ip_address`
- [ ] Components: `add_dmx_component`, `configure_dmx_receive`, `configure_dmx_transmit`
- [ ] GDTF/MVR: `import_gdtf_fixture`, `configure_gdtf_settings`, `import_mvr_scene`, `export_mvr_scene`

### 40.6 OSC
- [ ] Server: `create_osc_server`, `set_osc_server_port`, `start_osc_server`, `stop_osc_server`
- [ ] Client: `create_osc_client`, `set_osc_client_target`
- [ ] Messages: `send_osc_message`, `send_osc_bundle`, `register_osc_address_handler`
- [ ] Binding: `bind_osc_to_property`, `bind_osc_to_function`

### 40.7 MIDI
- [ ] Devices: `list_midi_devices`, `open_midi_input`, `open_midi_output`, `close_midi_device`
- [ ] Messages: `send_midi_note_on`, `send_midi_note_off`, `send_midi_control_change`, `send_midi_program_change`, `send_midi_pitch_bend`
- [ ] Events: `register_midi_note_handler`, `register_midi_cc_handler`
- [ ] Binding: `bind_midi_to_property`, `bind_midi_cc_to_float`

### 40.8 Timecode
- [ ] `set_timecode_provider`, `configure_timecode_framerate`
- [ ] `configure_genlock_source`, `set_custom_timecode`, `configure_timecode_offset`
- [ ] `configure_ltc_input`, `configure_ltc_output`

</details>

<a id="phase-41"></a>
## Phase 41: XR Plugins (VR/AR/MR) (Partial)

**New since 0.6.0:** `system_control` `configure_xr` (the XR template's project choices: single-pass stereo, forward shading, MSAA) and `verify_xr` (what keeps a project from working on a headset).

<details>
<summary><b>The list</b>: 38 items, none ticked</summary>

### 41.1 OpenXR
- [ ] System: `get_openxr_runtime_name`, `configure_openxr_settings`
- [ ] Tracking: `configure_tracking_origin`, `get_hmd_transform`, `get_controller_transform`, `configure_hand_tracking`
- [ ] Actions: `create_openxr_action_set`, `add_openxr_action`, `bind_action_to_controller`, `configure_action_binding`
- [ ] Extensions: `enable_openxr_extension`, `configure_passthrough`, `configure_hand_mesh`
- [ ] Haptics: `trigger_haptic_feedback`, `configure_haptic_settings`

### 41.2 Meta Quest
- [ ] Platform: `configure_quest_settings`, `set_cpu_gpu_level`, `configure_foveated_rendering`, `configure_compositor_layers`
- [ ] Passthrough: `enable_passthrough`, `configure_passthrough_style`, `create_passthrough_layer`
- [ ] Anchors: `create_spatial_anchor`, `save_spatial_anchor`, `load_spatial_anchors`, `share_spatial_anchor`
- [ ] Scene: `enable_scene_capture`, `get_room_layout`, `get_scene_planes`, `get_scene_volumes`
- [ ] Hand: `enable_quest_hand_tracking`, `get_hand_skeleton`, `get_hand_gestures`, `configure_hand_mesh`
- [ ] Body: `enable_quest_body_tracking`, `get_body_skeleton`
- [ ] Face: `enable_quest_face_tracking`, `get_face_expressions`
- [ ] Eye: `enable_quest_eye_tracking`, `get_eye_gaze`

### 41.3 SteamVR
- [ ] System: `configure_steamvr_settings`, `get_steamvr_runtime_version`
- [ ] Chaperone: `configure_chaperone_bounds`, `get_chaperone_bounds`, `set_chaperone_color`
- [ ] Controllers: `configure_controller_bindings`, `get_controller_model`
- [ ] Overlays: `create_steamvr_overlay`, `set_overlay_transform`, `set_overlay_texture`
- [ ] Skeletal: `configure_skeletal_tracking`, `get_skeletal_data`

### 41.4 Apple ARKit
- [ ] Session: `configure_arkit_session`, `start_arkit_session`, `pause_arkit_session`
- [ ] Tracking: `configure_world_tracking`, `configure_image_tracking`, `configure_object_tracking`, `configure_body_tracking`, `configure_face_tracking`
- [ ] Anchors: `get_tracked_planes`, `create_arkit_anchor`, `get_tracked_images`, `get_tracked_objects`
- [ ] Occlusion: `enable_people_occlusion`, `enable_scene_depth`, `configure_lidar_meshing`
- [ ] Environment: `capture_environment_probe`, `get_light_estimation`
- [ ] Face: `get_face_geometry`, `get_face_blendshapes`, `get_eye_tracking`

### 41.5 Google ARCore
- [ ] Session: `configure_arcore_session`, `check_arcore_availability`
- [ ] Tracking: `configure_arcore_world_tracking`, `configure_arcore_image_tracking`, `configure_arcore_face_tracking`
- [ ] Planes: `get_arcore_planes`, `configure_plane_detection`
- [ ] Depth: `enable_arcore_depth`, `get_depth_image`
- [ ] Cloud: `host_cloud_anchor`, `resolve_cloud_anchor`
- [ ] Geospatial: `enable_geospatial`, `get_geospatial_pose`, `create_geospatial_anchor`

### 41.6 Varjo
- [ ] `configure_varjo_settings`, `set_varjo_foveated_rendering`
- [ ] MR: `enable_varjo_video_passthrough`, `configure_passthrough_blend`, `configure_depth_test`
- [ ] Eye: `enable_varjo_eye_tracking`, `get_eye_gaze_data`, `configure_gaze_data_output`

### 41.7 HoloLens
- [ ] `configure_hololens_settings`, `set_holographic_remoting`
- [ ] Spatial: `configure_spatial_mapping`, `get_spatial_mesh`, `create_spatial_anchor`
- [ ] QR: `enable_qr_tracking`, `get_tracked_qr_codes`
- [ ] Hand: `configure_hand_tracking`, `get_hand_joint_data`, `configure_hand_mesh`
- [ ] Voice: `register_voice_command`, `configure_voice_recognition`

</details>

<a id="phase-42"></a>
## Phase 42: AI & NPC Plugins (Planned)

<details>
<summary><b>The list</b>: 13 items, none ticked</summary>

### 42.1 Convai
- [ ] Characters: `create_convai_character`, `configure_character_backstory`, `set_character_personality`
- [ ] Conversation: `start_conversation`, `send_text_to_character`, `send_voice_to_character`, `get_character_response`
- [ ] Actions: `configure_character_actions`, `trigger_character_action`
- [ ] Lip Sync: `configure_convai_lipsync`, `map_visemes_to_morphs`

### 42.2 Inworld AI
- [ ] Characters: `create_inworld_character`, `configure_character_brain`, `set_character_goals`
- [ ] Integration: `connect_inworld_service`, `configure_inworld_settings`
- [ ] Conversation: `start_inworld_session`, `send_player_message`, `receive_character_response`
- [ ] Emotions: `get_character_emotion`, `configure_emotion_response`

### 42.3 NVIDIA ACE
- [ ] `configure_audio2face`
- [ ] `process_audio_to_blendshapes`
- [ ] `stream_audio_to_face`
- [ ] `configure_blendshape_mapping`
- [ ] `set_emotion_weights`

</details>

<a id="phase-43"></a>
## Phase 43: Online Services Plugins (Partial)

**New since 0.6.0:** `manage_networking` `configure_online_services`, `verify_online_services`, `test_matchmaking` (a second player joining in a networked Play), `make_hotfix`, `verify_hotfix` (LiveOps hotfixes).

<details>
<summary><b>The list</b>: 1 of 45 ticked</summary>

### 43.1 Online Subsystem (Core)
- [ ] `get_online_subsystem`, `configure_default_subsystem`
- [ ] Identity: `login`, `logout`, `get_player_nickname`, `get_unique_net_id`
- [ ] Sessions: `create_session`, `find_sessions`, `join_session`, `destroy_session`, `register_player`, `unregister_player`, `get_session_state`
- [ ] Friends: `get_friends_list`, `send_friend_invite`, `accept_friend_invite`, `get_friend_presence`
- [ ] Achievements: `get_achievements`, `unlock_achievement`, `get_achievement_progress`, `write_achievement_progress`
- [ ] Leaderboards: `read_leaderboard`, `write_leaderboard`, `get_leaderboard_entries`
- [ ] Stats: `read_stats`, `write_stats`
- [x] Voice: `mute_player` (`manage_networking`, the Online Subsystem's voice interface)
- [ ] Voice: `configure_voice_chat`, `set_voice_volume`

### 43.2 Epic Online Services (EOS)
- [ ] Platform: `initialize_eos`, `configure_eos_settings`
- [ ] Auth: `login_eos`, `link_account`, `get_eos_product_user_id`, `login_with_connect`, `create_device_id`
- [ ] Lobby: `create_eos_lobby`, `find_eos_lobbies`, `join_eos_lobby`, `leave_eos_lobby`, `update_lobby_attributes`
- [ ] P2P: `configure_p2p`, `create_socket`, `send_p2p_message`, `receive_p2p_message`
- [ ] Voice: `join_eos_voice_room`, `leave_eos_voice_room`, `mute_eos_player`
- [ ] Achievements: `define_eos_achievements`, `unlock_eos_achievement`, `get_player_achievements`
- [ ] Stats: `ingest_eos_stat`, `query_player_stats`
- [ ] Leaderboards: `query_eos_leaderboard`, `submit_leaderboard_score`
- [ ] Storage: `write_player_storage`, `read_player_storage`, `delete_player_storage`, `query_title_storage`, `read_title_storage_file`
- [ ] Anti-Cheat: `configure_eos_anti_cheat`, `start_anti_cheat_session`

### 43.3 Steam
- [ ] Auth: `login_steam`, `get_steam_id`, `get_persona_name`
- [ ] Friends: `get_steam_friends`, `get_friend_avatar`, `get_friend_game_info`
- [ ] Achievements: `set_steam_achievement`, `clear_steam_achievement`, `indicate_achievement_progress`, `store_stats`
- [ ] Leaderboards: `find_steam_leaderboard`, `upload_leaderboard_score`, `download_leaderboard_entries`
- [ ] Workshop: `create_workshop_item`, `update_workshop_item`, `subscribe_workshop_item`, `get_subscribed_items`
- [ ] Cloud: `write_steam_cloud_file`, `read_steam_cloud_file`, `delete_steam_cloud_file`
- [ ] Rich Presence: `set_steam_rich_presence`, `clear_steam_rich_presence`
- [ ] Overlay: `activate_steam_overlay`, `activate_overlay_to_store`, `activate_overlay_to_user`
- [ ] Input: `configure_steam_input`, `get_steam_controller_state`
- [ ] Networking: `configure_steam_networking`, `send_steam_p2p_packet`

### 43.4 PlayStation Network (Requires External SDK)

> **Prerequisites**: PSN SDK must be installed and configured via PlayStation Partners portal BEFORE MCP can interact with these APIs. MCP can only configure/use these once the SDK is available in the project.

- [ ] `configure_psn_settings` (assumes SDK already installed)
- [ ] `login_psn`, `get_psn_user_id`
- [ ] `unlock_trophy`, `get_trophy_pack_info`
- [ ] `start_activity`, `end_activity`
- [ ] `create_player_session`, `join_player_session`
- [ ] `configure_psn_voice`

### 43.5 Xbox Live (Requires External SDK)

> **Prerequisites**: GDK must be installed and project registered in Partner Center BEFORE MCP can interact with these APIs.

- [ ] `configure_xbox_settings` (assumes GDK already installed)
- [ ] `login_xbox`, `get_xbox_user_id`, `get_gamertag`
- [ ] `unlock_xbox_achievement`, `get_achievement_status`
- [ ] `set_xbox_presence`, `get_friend_presence`
- [ ] `create_xbox_session`, `join_xbox_session`
- [ ] `write_connected_storage`, `read_connected_storage`

### 43.6 Nintendo Switch (Requires External SDK)

> **Prerequisites**: Nintendo SDK must be installed and project registered in Nintendo Developer Portal BEFORE MCP can interact with these APIs.

- [ ] `configure_switch_settings` (assumes SDK already installed)
- [ ] `get_switch_user`, `open_account_selector`
- [ ] `configure_nso`, `set_play_report`
- [ ] `configure_joycon`, `configure_hd_rumble`

</details>

<a id="phase-44"></a>
## Phase 44: Streaming & Distribution Plugins (Planned)

<details>
<summary><b>The list</b>: 11 items, none ticked</summary>

### 44.1 Pixel Streaming
- [ ] Server: `enable_pixel_streaming`, `configure_pixel_streaming_settings`
- [ ] Encoder: `set_encoder_type`, `set_target_bitrate`, `set_max_framerate`, `set_resolution`, `configure_quality_settings`
- [ ] Signaling: `configure_signaling_server`, `set_stun_server`, `set_turn_server`
- [ ] Input: `configure_input_handling`, `set_input_type`, `configure_touch_controller`
- [ ] Streaming: `start_streaming`, `stop_streaming`, `force_keyframe`
- [ ] Multi-Stream: `configure_multi_user`, `set_matchmaker_url`, `configure_sfu_connection`

### 44.2 Media Streaming
- [ ] RTSP: `create_rtsp_source`, `configure_rtsp_stream`
- [ ] NDI: `create_ndi_source`, `create_ndi_output`, `configure_ndi_settings`
- [ ] SRT: `create_srt_source`, `create_srt_output`, `configure_srt_settings`
- [ ] Blackmagic: `list_blackmagic_devices`, `create_blackmagic_input`, `create_blackmagic_output`, `configure_blackmagic_settings`
- [ ] AJA: `list_aja_devices`, `create_aja_input`, `create_aja_output`, `configure_aja_settings`

</details>

<a id="phase-45"></a>
## Phase 45: Utility Plugins (Partial)

**Status**: Baseline Python execution is documented and catalog-backed through `system_control.execute_python`. The rest of this phase remains planned plugin-specific utility expansion.

<details>
<summary><b>The list</b>: 2 of 32 ticked</summary>

### 45.1 Python Scripting
- [x] `execute_python` (inline code and file execution)
- [ ] `execute_python_script`, `execute_python_string`, `execute_python_file`
- [ ] `configure_python_paths`, `install_python_package`, `list_python_packages`
- [ ] `create_python_editor_utility`, `register_python_command`, `unregister_python_command`

### 45.2 Editor Scripting Utilities
- [ ] `create_editor_utility_widget`, `create_editor_utility_blueprint`, `create_asset_action`, `run_editor_utility`
- [ ] `create_editor_mode`, `register_editor_mode`, `configure_mode_toolkit`
- [ ] Menus: `add_menu_entry`, `add_toolbar_button`, `create_submenu`, `register_context_menu`
- [ ] Commands: `register_editor_command`, `bind_command_to_action`, `execute_editor_command`

### 45.3 Modeling Tools Editor Mode

> **Note**: Every item in this subsection is planned, which is why none is ticked. The overlapping geometry operations themselves are catalog-backed under `manage_geometry` (Phase 6) — `extrude`, `inset`, `bevel`, `bridge`, `fill_holes`, `weld_vertices`, `edge_split`, `flip_normals`, `simplify_mesh`, `remesh_uniform`, `remesh_voxel`, `boolean_*`, `transform_uvs`, `pack_uv_islands`, `unwrap_uv`, `lattice_deform`, `bend`, `twist` — but as geometry-script operations on Dynamic Mesh geometry (an in-memory `UDynamicMesh` component or asset), not as Modeling-Tools-Editor-Mode UI commands on a selected editor mesh. What is missing here is the editor-mode layer itself: selection, brushes, tool activation.

- [ ] `activate_modeling_tool`, `deactivate_modeling_tool`
- [ ] PolyEdit: `select_mesh_elements`, `transform_selection`, `extrude_selection`, `inset_selection`, `bevel_selection`, `bridge_edges`, `fill_hole`, `weld_edges`, `split_edges`, `triangulate`, `flip_normals`
- [ ] Sculpt: `set_sculpt_brush`, `set_brush_size`, `set_brush_strength`, `set_brush_falloff`, `sculpt_stroke`
- [ ] Deform: `apply_lattice_deform`, `apply_bend_deform`, `apply_twist_deform`
- [ ] UV: `open_uv_editor`, `select_uv_islands`, `transform_uvs`, `pack_uvs`, `unwrap_uvs`
- [ ] Mesh Ops: `simplify_mesh_tool`, `remesh_tool`, `boolean_tool`, `merge_meshes_tool`, `separate_meshes_tool`

### 45.4 Common UI Plugin
- [ ] `configure_ui_input_config`, `set_input_mode`, `configure_analog_cursor`
- [ ] `create_common_activatable_widget`, `create_common_button_base`, `create_common_tab_list`, `create_common_action_widget`
- [ ] `configure_navigation_rules`, `set_focus_widget`, `configure_back_action`
- [ ] `register_ui_action`, `bind_ui_action_to_input`

### 45.5 Paper2D
- [ ] Sprites: `create_sprite`, `configure_sprite_source`, `set_sprite_pivot`, `configure_sprite_collision`
- [ ] Flipbooks: `create_flipbook`, `add_flipbook_keyframe`, `set_flipbook_framerate`, `configure_flipbook_loop`
- [ ] Tile Maps: `create_tile_map`, `create_tile_set`, `add_tile_to_set`, `paint_tile`, `fill_tile_region`, `configure_tile_collision`
- [ ] Actors: `spawn_paper_sprite_actor`, `spawn_paper_flipbook_actor`, `configure_paper_character`

### 45.6 Procedural Mesh Component
- [ ] `create_procedural_mesh_component`
- [ ] `create_mesh_section`, `update_mesh_section`, `clear_mesh_section`, `clear_all_mesh_sections`
- [ ] `set_mesh_vertices`, `set_mesh_triangles`, `set_mesh_normals`, `set_mesh_uvs`, `set_mesh_colors`, `set_mesh_tangents`
- [ ] `set_collision_from_mesh`, `add_collision_convex_mesh`, `clear_collision_convex_meshes`
- [x] `convert_to_static_mesh` — the one shared capability in this phase, catalog-backed as
      `manage_geometry.convert_to_static_mesh` (Phase 6.8), not as a ProceduralMeshComponent
      authoring flow; the rest of 45.6 remains planned

### 45.7 Variant Manager
- [ ] `create_variant_set`, `add_variant`, `configure_variant_properties`
- [ ] `set_variant_dependencies`, `set_exclusive_variants`
- [ ] `capture_variant_thumbnail`, `set_variant_thumbnail`
- [ ] `activate_variant`, `get_active_variants`
- [ ] `export_variant_configuration`

</details>

<a id="phase-46"></a>
## Phase 46: Physics & Destruction Plugins (Partial)

**New since 0.6.0:** `animation_physics` `make_destructible`, `verify_destruction`, `test_collapse` (Chaos Destruction, with PlanarCut's Voronoi cuts); `record_sim_cache`, `verify_sim_cache`, `compare_sim_cache` (Chaos Caching); `make_flesh_asset`, `verify_flesh_asset` (Chaos Flesh); `make_cloth_asset`, `make_cloth_dataflow` (Chaos Cloth assets); `compile_vehicle`, `audit_vehicle` (Chaos Vehicles). Forces solved and then checked: `compile_flight`, `compile_orbits`, `compile_fire_spread`, `compile_soil_sinkage`, `compile_weather_surfaces` and `compile_physics_puzzle`, each with its `audit_*`; `verify_cloth_asset` and `verify_cloth_dataflow`.

<details>
<summary><b>The list</b>: 21 items, none ticked</summary>

### 46.1 Chaos Destruction
- [ ] Collection: `create_geometry_collection`, `add_geometry_to_collection`, `remove_geometry_from_collection`
- [ ] Fracturing: `apply_uniform_fracture`, `apply_clustered_fracture`, `apply_radial_fracture`, `apply_planar_fracture`, `apply_brick_fracture`, `apply_mesh_fracture`, `configure_fracture_settings`
- [ ] Clustering: `set_cluster_group`, `configure_cluster_level`, `auto_cluster`
- [ ] Damage: `configure_damage_threshold`, `apply_damage`, `enable_strain_damage`
- [ ] Materials: `set_interior_material`, `configure_interior_uv_scale`
- [ ] Physics: `configure_rigid_body_settings`, `set_sleeping_threshold`, `configure_collision_filter`
- [ ] Fields: `add_anchor_field`, `remove_anchor_field`, `create_field_system`, `add_radial_falloff_field`, `add_uniform_vector_field`, `add_radial_vector_field`, `add_plane_falloff_field`, `add_noise_field`, `add_kill_field`

### 46.2 Chaos Vehicles
- [ ] Setup: `create_chaos_wheeled_vehicle`, `create_chaos_hover_vehicle`
- [ ] Wheels: `add_wheel_setup`, `configure_wheel_physics`, `set_wheel_radius`, `set_wheel_width`, `configure_wheel_suspension`, `configure_wheel_friction`, `configure_wheel_brake`, `configure_anti_roll_bar`
- [ ] Engine: `configure_engine_torque_curve`, `set_max_rpm`, `set_engine_idle_rpm`, `configure_throttle_response`
- [ ] Transmission: `configure_transmission`, `set_gear_ratios`, `set_final_drive_ratio`, `configure_gear_change_time`
- [ ] Steering: `configure_steering_curve`, `set_max_steering_angle`, `configure_ackermann_steering`
- [ ] Aero: `configure_drag`, `configure_downforce`
- [ ] Effects: `configure_skid_marks`, `configure_tire_smoke`, `configure_engine_audio`, `configure_exhaust_vfx`

### 46.3 Chaos Cloth
- [ ] `create_cloth_asset`, `configure_cloth_config`
- [ ] Properties: `set_mass`, `set_edge_stiffness`, `set_bending_stiffness`, `set_area_stiffness`, `configure_damping`, `configure_collision_thickness`, `configure_friction`
- [ ] Painting: `paint_max_distance`, `paint_backstop_distance`, `paint_backstop_radius`
- [ ] LOD: `configure_cloth_lod`, `set_lod_transition`

### 46.4 Chaos Flesh
- [ ] `create_flesh_asset`, `configure_flesh_deformer`
- [ ] `configure_flesh_simulation`, `set_flesh_stiffness`, `set_flesh_damping`
- [ ] `configure_flesh_collision`

</details>

<a id="phase-47"></a>
## Phase 47: Accessibility System (Planned)

**Goal**: Complete accessibility features for inclusive game design.<br>
**Tool**: **none**. `manage_accessibility` does not exist as a canonical parent tool — the current catalog has 23 parent tools and accessibility is not among them. The name is a placeholder for a future capability family, not a shipping surface.<br>
**Status**: **Nothing in this phase is implemented.** All 37 listed items in 47.1-47.6 are unticked because the catalog contains no accessibility capability. Related, new since 0.6.0: `manage_blueprint compile_ui_theme` solves a UI theme's text contrast to WCAG (in OKLCH) and `audit_ui_theme` checks it; neither is an accessibility setting a player changes.

<details>
<summary><b>The list</b>: 37 items, none ticked</summary>

### 47.1 Visual Accessibility
- [ ] `create_colorblind_filter` (protanopia, deuteranopia, tritanopia)
- [ ] `configure_colorblind_simulation`
- [ ] `set_ui_scale`, `set_font_scale`
- [ ] `configure_high_contrast_mode`
- [ ] `set_screen_reader_text` (for UI elements)
- [ ] `configure_text_to_speech`
- [ ] `set_color_coding_alternatives` (shapes, patterns)

### 47.2 Subtitle System
- [ ] `create_subtitle_widget`
- [ ] `configure_subtitle_style` (font, size, color, background)
- [ ] `set_subtitle_position`
- [ ] `configure_speaker_identification`
- [ ] `configure_caption_timing`
- [ ] `add_directional_indicators` (sound direction)
- [ ] `configure_subtitle_presets` (small, medium, large, custom)

### 47.3 Audio Accessibility
- [ ] `configure_mono_audio`
- [ ] `configure_audio_visualization` (visual sound indicators)
- [ ] `create_sound_indicator_widget`
- [ ] `configure_haptic_audio_feedback`
- [ ] `set_audio_balance` (left/right)

### 47.4 Motor Accessibility
- [ ] `configure_control_remapping_ui`
- [ ] `configure_hold_vs_toggle`
- [ ] `configure_input_timing` (QTE timing, combo windows)
- [ ] `configure_auto_aim_strength`
- [ ] `configure_one_handed_mode`
- [ ] `configure_sticky_keys`
- [ ] `configure_input_buffering`

### 47.5 Cognitive Accessibility
- [ ] `configure_difficulty_presets`
- [ ] `configure_objective_reminders`
- [ ] `configure_navigation_assistance`
- [ ] `configure_puzzle_hints`
- [ ] `configure_content_warnings`
- [ ] `configure_motion_sickness_options` (FOV, camera shake, motion blur)

### 47.6 Accessibility Presets
- [ ] `create_accessibility_preset`
- [ ] `apply_accessibility_preset`
- [ ] `export_accessibility_settings`
- [ ] `import_accessibility_settings`
- [ ] `configure_accessibility_menu`

</details>

<a id="phase-48"></a>
## Phase 48: Modding & UGC System (Partial)

**Goal**: Enable mod support and user-generated content within Unreal Engine.<br>
**Tool**: **none**. `manage_modding` does not exist as a canonical parent tool — the current catalog has 23 parent tools and modding is not among them (see [`action-reference.generated.md`](action-reference.generated.md) for the authoritative list). The name below is a placeholder for a future capability family, not a shipping surface.<br>
**Status**: None of the 32 listed items in 48.1-48.6 is implemented as listed: the catalog has no pak loading, mod discovery, asset override, mod SDK, sandbox or Steam Workshop action. What exists is the content side named above: `make_ugc_pack` makes a mod or DLC content plugin and `verify_ugc_pack` checks one; it does not tick any item below. This phase is scope to preserve, not a status to report.

**New since 0.6.0:** `system_control` `make_ugc_pack`, `verify_ugc_pack` (mod and DLC content plugins).

<details>
<summary><b>The list</b>: 32 items, none ticked</summary>

### 48.1 Pak/Mod Loading
- [ ] `configure_mod_loading_paths`
- [ ] `scan_for_mod_paks`
- [ ] `load_mod_pak`, `unload_mod_pak`
- [ ] `get_mod_info` (metadata, version, dependencies)
- [ ] `validate_mod_pak`
- [ ] `configure_mod_load_order`
- [ ] `configure_mod_priority`

### 48.2 Mod Discovery
- [ ] `create_mod_browser_widget`
- [ ] `list_installed_mods`
- [ ] `enable_mod`, `disable_mod`
- [ ] `get_mod_thumbnail`
- [ ] `get_mod_dependencies`
- [ ] `check_mod_compatibility`

### 48.3 Asset Replacement
- [ ] `configure_asset_override_paths`
- [ ] `register_mod_asset_redirect`
- [ ] `get_modded_asset_list`
- [ ] `restore_original_asset`

### 48.4 Mod SDK Generation
- [ ] `export_moddable_headers`
- [ ] `create_mod_template_project`
- [ ] `configure_exposed_classes`
- [ ] `configure_moddable_data_assets`
- [ ] `generate_mod_documentation`

### 48.5 Sandboxing & Security
- [ ] `configure_mod_sandbox`
- [ ] `set_allowed_mod_operations`
- [ ] `configure_mod_memory_limits`
- [ ] `log_mod_activity`
- [ ] `validate_mod_content` (check for exploits)

### 48.6 Steam Workshop Integration (via Steam OSS)
- [ ] `upload_to_workshop` (requires Steam SDK)
- [ ] `download_workshop_item`
- [ ] `get_subscribed_workshop_items`
- [ ] `configure_workshop_item_metadata`
- [ ] `update_workshop_item`

> **Note**: Steam Workshop integration requires Steam SDK to be configured (Phase 43.3). MCP handles the UE-side integration.

</details>

# Summary

## Statistics

**Estimated Actions** is a **planning estimate of the intended surface, not a measured metric**. Nothing in the repo counts toward it, and the row totals are not the number of callable actions. What is callable is stated per phase and, authoritatively, in [`action-reference.generated.md`](action-reference.generated.md).

| Category | Phases | Status | Estimated Actions (planned, not measured) |
|----------|--------|--------|-------------------------------------------|
| Foundation (1-4) | 4 | Complete | ~160 |
| Infrastructure (5) | 1 | Complete | ~20 |
| Content Creation (6-12) | 7 | Mixed — 7, 10, 12 Partial | ~400 |
| Gameplay Systems (13-18) | 6 | Mixed — 13-15, 17, 18 Partial | ~300 |
| UI/UX (19) | 1 | Partial | ~80 |
| Networking & Framework (20-22) | 3 | Partial | ~100 |
| World & Environment (23-28) | 6 | Mixed — 23 Partial, 24-28 Complete | ~200 |
| Rendering & Post (29) | 1 | Code complete; live-acceptance record pending | ~80 |
| Cinematics & Media (30) | 1 | Complete (live-validated on UE 5.7.4 only) | ~80 |
| Data & Persistence (31) | 1 | Seeded, mostly planned | ~50 |
| Build & Deploy (32) | 1 | Seeded, mostly planned | ~35 |
| Testing & Quality (33) | 1 | Seeded, mostly planned | ~35 |
| Editor Utilities (34) | 1 | Partial (34.1, 34.3, 34.5, 34.8 and 34.9 contain shipped items) | ~60 |
| Additional Systems (35) | 1 | Seeded, mostly planned | ~80 |
| Plugin: Character (36) | 1 | Seeded since 0.6.0, rest planned | ~60 |
| Plugin: Asset/Content (37) | 1 | Seeded (37.1 only), rest planned | ~150 |
| Plugin: Audio Middleware (38) | 1 | Planned | ~80 |
| Plugin: Motion Capture (39) | 1 | Seeded since 0.6.0, rest planned | ~70 |
| Plugin: Virtual Production (40) | 1 | Seeded since 0.6.0, rest planned | ~150 |
| Plugin: XR (41) | 1 | Seeded since 0.6.0, rest planned | ~150 |
| Plugin: AI/NPC (42) | 1 | Planned | ~30 |
| Plugin: Online Services (43) | 1 | Seeded, mostly planned | ~160 |
| Plugin: Streaming (44) | 1 | Planned | ~50 |
| Plugin: Utilities (45) | 1 | Partial (45.1 Python and 45.6 shared mesh conversion) | ~100 |
| Plugin: Physics/Destruction (46) | 1 | Seeded since 0.6.0, rest planned | ~80 |
| Accessibility (47) | 1 | Planned | ~40 |
| Modding & UGC (48) | 1 | Seeded since 0.6.0 (content packs only), rest planned | ~25 |
| **TOTAL** | **48** | | **~2,825 (planning estimate)** |

The Partial phases identify gaps in the current catalog, whether the proposed action was removed or never offered under that name. Phases 31-37, 39-41, 43, 45, 46 and 48 have some implemented actions on existing canonical tools, but their expanded roadmap scope remains planned; Phases 38, 42, 44 and 47 have none. A "Complete" phase describes the documented scope, not live-test coverage across every engine version.

## What This Enables

If the planned ~2,825-action surface is ever built out — a planning estimate, not a measured metric — the platform would cover all Unreal Engine systems and major plugins for:

- **Complete Game Development**: Build any genre (FPS, RPG, Racing, Platformer, etc.)
- **Animated Films**: Full pipeline from character to final render
- **Virtual Production**: LED walls, motion capture, real-time compositing
- **VR/AR Experiences**: All major headsets and AR platforms
- **ArchViz**: CAD import, materials, lighting, walkthroughs
- **Live Events**: DMX, OSC, MIDI, timecode sync
- **Cloud Gaming**: Pixel streaming, multi-user sessions
- **Console Development**: PS5, Xbox, Switch support (once SDKs installed externally)
- **Mobile Development**: iOS ARKit, Android ARCore
- **Accessible Games**: Full accessibility support (colorblind, subtitles, motor, cognitive)
- **Mod-Friendly Games**: Pak loading, mod browser, asset override, workshop integration

## Legend

- [x] **Checked**: the listed action is documented and catalog-backed, or the infrastructure item is implemented. This does not imply live verification on every engine version. Unit tests include executable TypeScript and mock tests; static schema and source-contract checks supplement, rather than replace, live Unreal integration tests.
- [ ] **Planned**: the stated workflow is not implemented. A similarly named action may exist in another domain without implementing this workflow. Some missing action names were removed; others were never in the catalog.
- **Phase heading tags**: `(Complete)` describes implemented documented scope; `(Partial)` indicates unchecked or struck-through gaps; `(Planned)` indicates unimplemented phase scope. Phase 29 explicitly awaits live verification. These labels are not engine-compatibility certifications.

> **Parent tool names**: the 23 canonical parents are **internal routing boundaries** behind the single public `unreal` tool, never listed by `tools/list`. A `manage_*` name in Phases 31-48 that is not one of those 23 is a capability-family placeholder, not a shipping surface.

## Contributing

This roadmap represents a massive undertaking. Contributions are welcome for any phase. See [CONTRIBUTING.md](../CONTRIBUTING.md) for guidelines.

Each new action requires:
1. A capability record under `src/tools/catalog/capabilities/records/` (then `npm run registry:generate`)
2. C++ handler in `plugins/EngineWire/Source/.../Private/`
3. Integration test
