<!-- GENERATED FILE - DO NOT EDIT.
     Regenerate with `npm run registry:generate`; `npm run registry:check` gates drift.
     Source of truth: src/tools/catalog/capabilities/records/** -->

# Action reference

Catalog revision: `5716d637ee44f147`

Both transports expose exactly ONE public MCP tool, `unreal`, with the four
operations `search` / `describe` / `execute` / `configure`; an app signed in
through remote access is also listed `unreal_look`: `search`, `describe` and
`execute`, with `execute` held to capabilities whose effect is `read`. The
parent tools named in these tables are an INTERNAL routing boundary: they are
never listed by `tools/list` and a direct `tools/call` on one returns a
`DIRECT_TOOL_CALL_REMOVED` receipt rather than executing
(`McpNativeGatewayDirectCallMigration.cpp`).

The catalog declares 795 capabilities across
23 internal parent tools.
Every row is derived from the capability record that the gateway actually
validates against, so `execute` cannot accept an action this table omits.

## Reading a row

- **Capability** — the canonical id. Pass it to `describe`/`execute` as the
  `tool` + `action` pair shown in the same row.
- **Effect** — `read` | `write` | `destructive` (`behavior.effect`).
- **Scope** — the capability scope the caller must hold
  (`policy.requiredScope`). Scope membership is EXACT-SET with an `admin`
  wildcard: holding `write` does NOT imply `read`. A call that sends a
  parameter listed in `policy.raisedBy` needs that scope as well (sending
  `inputs` to `control_actor.get_transform` presses keys, so it needs `read`
  and `write`).
- **Consent** — `none` | `explicit` | `elevated` (`policy.consent`). A
  non-`none` value must be satisfied by an execute-envelope `consent`
  sibling naming THAT capability; it is never a handler parameter.
- **Legacy pairs** — the pre-gateway `{tool, action}` spellings that still
  resolve to this capability.

## Per-parent totals

| Parent tool | Capabilities | read | write | destructive | Domains |
| --- | --- | --- | --- | --- | --- |
| `animation_physics` | 87 | 28 | 56 | 3 | animation physics |
| `build_environment` | 84 | 25 | 56 | 3 | environment |
| `control_actor` | 38 | 10 | 25 | 3 | actor |
| `control_editor` | 36 | 13 | 20 | 3 | editor |
| `inspect` | 38 | 30 | 7 | 1 | inspect |
| `manage_ai` | 41 | 17 | 24 | 0 | manage ai |
| `manage_asset` | 77 | 24 | 48 | 5 | asset, datatable, enum, material, struct, texture |
| `manage_audio` | 36 | 12 | 24 | 0 | audio |
| `manage_blueprint` | 59 | 21 | 30 | 8 | blueprint, widget |
| `manage_character` | 15 | 4 | 11 | 0 | manage character |
| `manage_combat` | 12 | 4 | 8 | 0 | manage combat |
| `manage_effect` | 22 | 6 | 14 | 2 | manage effect |
| `manage_gas` | 9 | 3 | 6 | 0 | manage gas |
| `manage_geometry` | 24 | 5 | 19 | 0 | world |
| `manage_interaction` | 4 | 2 | 2 | 0 | manage interaction |
| `manage_inventory` | 7 | 2 | 5 | 0 | manage inventory |
| `manage_level` | 20 | 4 | 13 | 3 | level |
| `manage_level_structure` | 13 | 4 | 8 | 1 | world |
| `manage_networking` | 34 | 11 | 20 | 3 | networking |
| `manage_pcg` | 6 | 1 | 5 | 0 | world |
| `manage_sequence` | 36 | 7 | 28 | 1 | cinematics, manage sequence, media, movie_render, replay, sequence, take_recorder |
| `manage_tools` | 18 | 9 | 9 | 0 | tools |
| `system_control` | 79 | 36 | 35 | 8 | audio, build, console, diagnostics, insights, logs, performance, project, python, render, security, system, viewport, widget |

## Capabilities requiring consent

95 of 795 capabilities require consent.

| Capability | Tool | Action | Effect | Consent |
| --- | --- | --- | --- | --- |
| `animation_physics.cleanup` | `animation_physics` | `cleanup` | destructive | explicit |
| `animation_physics.make_destructible` | `animation_physics` | `make_destructible` | destructive | explicit |
| `animation_physics.remove_skeleton_element` | `animation_physics` | `remove_bone` | destructive | explicit |
| `asset.acquire_asset_locks` | `manage_asset` | `acquire_asset_locks` | write | explicit |
| `asset.apply_graph_ir` | `manage_asset` | `apply_graph_ir` | write | explicit |
| `asset.bulk_delete` | `manage_asset` | `bulk_delete` | destructive | elevated |
| `asset.calibrate_material_costs` | `manage_asset` | `calibrate_material_costs` | write | explicit |
| `asset.clean_import` | `manage_asset` | `clean_import` | write | explicit |
| `asset.create_data_asset` | `manage_asset` | `create_data_asset` | write | explicit |
| `asset.create_folder` | `manage_asset` | `create_folder` | write | explicit |
| `asset.create_render_target` | `manage_asset` | `manage_texture` | write | explicit |
| `asset.delete` | `manage_asset` | `delete` | destructive | elevated |
| `asset.duplicate` | `manage_asset` | `duplicate` | write | explicit |
| `asset.edit_material_instance` | `manage_asset` | `add_material_parameter` | write | explicit |
| `asset.harden_mesh` | `manage_asset` | `harden_mesh` | write | explicit |
| `asset.import` | `manage_asset` | `import` | write | explicit |
| `asset.import_marketplace_asset` | `manage_asset` | `add_fab_asset_to_project` | write | explicit |
| `asset.maintain_content` | `manage_asset` | `bulk_rename` | write | explicit |
| `asset.move` | `manage_asset` | `move` | write | explicit |
| `asset.nanite_rebuild_mesh` | `manage_asset` | `manage_render` | write | explicit |
| `asset.open_usd_stage` | `manage_asset` | `open_usd_stage` | write | explicit |
| `asset.process_asset` | `manage_asset` | `generate_thumbnail` | write | explicit |
| `asset.reimport` | `manage_asset` | `reimport` | write | explicit |
| `asset.release_asset_locks` | `manage_asset` | `release_asset_locks` | write | explicit |
| `asset.rename` | `manage_asset` | `rename` | write | explicit |
| `asset.set_metadata` | `manage_asset` | `set_metadata` | write | explicit |
| `asset.share_material_parents` | `manage_asset` | `share_material_parents` | write | explicit |
| `asset.simplify_blueprint_graph` | `manage_asset` | `simplify_blueprint_graph` | write | explicit |
| `asset.simplify_material_graph` | `manage_asset` | `simplify_material_graph` | write | explicit |
| `asset.source_control` | `manage_asset` | `source_control_checkout` | write | explicit |
| `asset.sync_usd_stage` | `manage_asset` | `sync_usd_stage` | write | explicit |
| `blueprint.convert_actors_to_blueprint` | `manage_blueprint` | `convert_actors_to_blueprint` | destructive | explicit |
| `blueprint.delete_animation` | `manage_blueprint` | `delete_animation` | destructive | explicit |
| `blueprint.delete_node` | `manage_blueprint` | `delete_node` | destructive | explicit |
| `blueprint.remove_function` | `manage_blueprint` | `remove_function` | destructive | explicit |
| `blueprint.remove_scs_component` | `manage_blueprint` | `remove_scs_component` | destructive | explicit |
| `blueprint.remove_variable` | `manage_blueprint` | `remove_variable` | destructive | explicit |
| `blueprint.remove_widget` | `manage_blueprint` | `remove_widget` | destructive | explicit |
| `blueprint.remove_widget_viewmodel` | `manage_blueprint` | `remove_widget_viewmodel` | destructive | explicit |
| `build_environment.delete` | `build_environment` | `delete` | destructive | explicit |
| `build_environment.remove_foliage` | `build_environment` | `remove_foliage` | destructive | explicit |
| `build_environment.remove_spline_point` | `build_environment` | `remove_spline_point` | destructive | explicit |
| `control_actor.call_actor_function` | `control_actor` | `call_actor_function` | destructive | elevated |
| `control_actor.delete` | `control_actor` | `delete` | destructive | explicit |
| `control_actor.replace_actors` | `control_actor` | `replace_actors` | destructive | explicit |
| `control_editor.call_editor_tool_destructive` | `control_editor` | `control_editor` | destructive | elevated |
| `control_editor.invoke_reflected_function` | `control_editor` | `control_editor` | destructive | elevated |
| `control_editor.restart_editor` | `control_editor` | `restart_editor` | destructive | explicit |
| `datatable.create_data_registry` | `manage_asset` | `create_data_registry` | write | explicit |
| `datatable.delete_data_table_row` | `manage_asset` | `delete_data_table_row` | destructive | elevated |
| `datatable.edit_data_table` | `manage_asset` | `create_data_table` | write | explicit |
| `enum.delete_enum` | `manage_asset` | `delete_enum` | destructive | elevated |
| `enum.edit_enum` | `manage_asset` | `create_enum` | write | explicit |
| `inspect.delete_object` | `inspect` | `control_actor` | destructive | explicit |
| `manage_effect.cleanup` | `manage_effect` | `cleanup` | destructive | explicit |
| `manage_effect.remove_niagara_node` | `manage_effect` | `remove_niagara_node` | destructive | explicit |
| `manage_level.delete` | `manage_level` | `delete_level` | destructive | explicit |
| `manage_level.move_actors_to_level` | `manage_level` | `move_actors_to_level` | destructive | explicit |
| `manage_level.remove_sublevel` | `manage_level` | `remove_sublevel` | destructive | explicit |
| `manage_level_structure.remove_volume` | `manage_level_structure` | `remove_volume` | destructive | explicit |
| `manage_networking.remove_legacy_mapping` | `manage_networking` | `manage_input` | destructive | explicit |
| `manage_networking.remove_local_player` | `manage_networking` | `manage_sessions` | destructive | explicit |
| `manage_networking.remove_mapping` | `manage_networking` | `manage_input` | destructive | explicit |
| `manage_networking.test_matchmaking` | `manage_networking` | `test_matchmaking` | write | explicit |
| `manage_tools.create_connect_link` | `manage_tools` | `create_connect_link` | write | elevated |
| `material.add_function_io` | `manage_asset` | `add_function_input` | write | explicit |
| `material.add_material_node` | `manage_asset` | `add_material_node` | write | explicit |
| `material.compile_material` | `manage_asset` | `compile_material` | write | explicit |
| `material.configure_layer_blend` | `manage_asset` | `configure_layer_blend` | write | explicit |
| `material.connect_nodes` | `manage_asset` | `connect_nodes` | write | explicit |
| `material.create_material` | `manage_asset` | `create_material` | write | explicit |
| `material.create_material_instance` | `manage_asset` | `create_material_instance` | write | explicit |
| `material.delete_node` | `manage_asset` | `delete_node` | write | explicit |
| `material.disconnect_nodes` | `manage_asset` | `disconnect_nodes` | write | explicit |
| `material.set_material_parameter` | `manage_asset` | `set_material_parameter` | write | explicit |
| `material.set_material_property` | `manage_asset` | `set_blend_mode` | write | explicit |
| `material.set_node_position` | `manage_asset` | `set_node_position` | write | explicit |
| `material.update_custom_expression` | `manage_asset` | `update_custom_expression` | write | explicit |
| `sequence.delete` | `manage_sequence` | `delete` | destructive | explicit |
| `struct.delete_struct` | `manage_asset` | `delete_struct` | destructive | elevated |
| `struct.edit_struct` | `manage_asset` | `create_struct` | write | explicit |
| `system_control.delete_output_file` | `system_control` | `delete_output_file` | destructive | explicit |
| `system_control.edit_cpp_class` | `system_control` | `edit_cpp_class` | write | explicit |
| `system_control.edit_save_game` | `system_control` | `edit_save_game` | destructive | explicit |
| `system_control.execute_python` | `system_control` | `system_control` | write | explicit |
| `system_control.remove_build_output` | `system_control` | `system_control` | destructive | explicit |
| `system_control.remove_cpp_class` | `system_control` | `remove_cpp_class` | destructive | explicit |
| `system_control.remove_plugin` | `system_control` | `system_control` | destructive | explicit |
| `system_control.rollback_agent` | `system_control` | `rollback_agent` | destructive | explicit |
| `system_control.run_recipe` | `system_control` | `run_recipe` | destructive | elevated |
| `system_control.run_script` | `system_control` | `run_script` | destructive | elevated |
| `texture.adjust_texture` | `manage_asset` | `adjust_curves` | write | explicit |
| `texture.configure_texture` | `manage_asset` | `set_compression_settings` | write | explicit |
| `texture.create_texture` | `manage_asset` | `create_gradient_texture` | write | explicit |
| `texture.export_texture` | `manage_asset` | `export_texture` | write | explicit |

## Full action reference

| Capability | Tool | Action | Effect | Scope | Consent | Legacy pairs |
| --- | --- | --- | --- | --- | --- | --- |
| `animation_physics.add_pose_search_entry` | `animation_physics` | `add_pose_search_entry` | write | write | none | `animation_physics.add_pose_search_entry` |
| `animation_physics.analyze_animation` | `animation_physics` | `analyze_animation` | read | read | none | `animation_physics.analyze_animation` |
| `animation_physics.assemble_modular_rig` | `animation_physics` | `assemble_modular_rig` | write | write | none | `animation_physics.assemble_modular_rig` |
| `animation_physics.audit_fire_spread` | `animation_physics` | `audit_fire_spread` | read | read | none | `animation_physics.audit_fire_spread` |
| `animation_physics.audit_flight` | `animation_physics` | `audit_flight` | read | read | none | `animation_physics.audit_flight` |
| `animation_physics.audit_locomotion` | `animation_physics` | `audit_locomotion` | read | read | none | `animation_physics.audit_locomotion` |
| `animation_physics.audit_orbits` | `animation_physics` | `audit_orbits` | read | read | none | `animation_physics.audit_orbits` |
| `animation_physics.audit_physics_puzzle` | `animation_physics` | `audit_physics_puzzle` | read | read | none | `animation_physics.audit_physics_puzzle` |
| `animation_physics.audit_skin_weights` | `animation_physics` | `audit_skin_weights` | read | read | none | `animation_physics.audit_skin_weights` |
| `animation_physics.audit_soil_sinkage` | `animation_physics` | `audit_soil_sinkage` | read | read | none | `animation_physics.audit_soil_sinkage` |
| `animation_physics.audit_vehicle` | `animation_physics` | `audit_vehicle` | read | read | none | `animation_physics.audit_vehicle` |
| `animation_physics.audit_weather_surfaces` | `animation_physics` | `audit_weather_surfaces` | read | read | none | `animation_physics.audit_weather_surfaces` |
| `animation_physics.auto_blend_space` | `animation_physics` | `auto_blend_space` | write | write | none | `animation_physics.auto_blend_space` |
| `animation_physics.bake_facial_layers` | `animation_physics` | `bake_facial_layers` | write | write | none | `animation_physics.bake_facial_layers` |
| `animation_physics.bind_cloth_to_skeletal_mesh` | `animation_physics` | `bind_cloth_to_skeletal_mesh` | write | write | none | `animation_physics.bind_cloth_to_skeletal_mesh` `animation_physics.assign_cloth_asset_to_mesh` |
| `animation_physics.bind_groom` | `animation_physics` | `bind_groom` | write | write | none | `animation_physics.bind_groom` |
| `animation_physics.clean_facial_animation` | `animation_physics` | `clean_facial_animation` | write | write | none | `animation_physics.clean_facial_animation` |
| `animation_physics.cleanup` | `animation_physics` | `cleanup` | destructive | destructive | explicit | `animation_physics.cleanup` |
| `animation_physics.compare_sim_cache` | `animation_physics` | `compare_sim_cache` | read | read | none | `animation_physics.compare_sim_cache` |
| `animation_physics.compile_fire_spread` | `animation_physics` | `compile_fire_spread` | write | write | none | `animation_physics.compile_fire_spread` |
| `animation_physics.compile_flight` | `animation_physics` | `compile_flight` | write | write | none | `animation_physics.compile_flight` |
| `animation_physics.compile_foot_lock` | `animation_physics` | `compile_foot_lock` | write | write | none | `animation_physics.compile_foot_lock` |
| `animation_physics.compile_orbits` | `animation_physics` | `compile_orbits` | write | write | none | `animation_physics.compile_orbits` |
| `animation_physics.compile_physics_animation` | `animation_physics` | `compile_physics_animation` | write | write | none | `animation_physics.compile_physics_animation` |
| `animation_physics.compile_physics_puzzle` | `animation_physics` | `compile_physics_puzzle` | write | write | none | `animation_physics.compile_physics_puzzle` |
| `animation_physics.compile_ragdoll` | `animation_physics` | `compile_ragdoll` | write | write | none | `animation_physics.compile_ragdoll` |
| `animation_physics.compile_rig_profile` | `animation_physics` | `compile_rig_profile` | write | write | none | `animation_physics.compile_rig_profile` |
| `animation_physics.compile_soil_sinkage` | `animation_physics` | `compile_soil_sinkage` | write | write | none | `animation_physics.compile_soil_sinkage` |
| `animation_physics.compile_squash_stretch` | `animation_physics` | `compile_squash_stretch` | write | write | none | `animation_physics.compile_squash_stretch` |
| `animation_physics.compile_stylized_rig` | `animation_physics` | `compile_stylized_rig` | write | write | none | `animation_physics.compile_stylized_rig` |
| `animation_physics.compile_vehicle` | `animation_physics` | `compile_vehicle` | write | write | none | `animation_physics.compile_vehicle` |
| `animation_physics.compile_weather_surfaces` | `animation_physics` | `compile_weather_surfaces` | write | write | none | `animation_physics.compile_weather_surfaces` |
| `animation_physics.configure_anim_graph_node` | `animation_physics` | `add_layered_blend_per_bone` | write | write | none | `animation_physics.configure_anim_graph_node` `animation_physics.add_layered_blend_per_bone` `animation_physics.set_anim_graph_node_value` |
| `animation_physics.configure_socket` | `animation_physics` | `configure_socket` | write | write | none | `animation_physics.configure_socket` `animation_physics.add_socket` `animation_physics.create_socket` `animation_physics.modify_socket` |
| `animation_physics.configure_vehicle` | `animation_physics` | `configure_vehicle` | write | write | none | `animation_physics.configure_vehicle` |
| `animation_physics.create_animation_asset` | `animation_physics` | `create_animation_asset` | write | write | none | `animation_physics.create_animation_asset` `animation_physics.create_animation_sequence` `animation_physics.create_montage` `animation_physics.create_blend_space` `animation_physics.create_blend_space_1d` `animation_physics.create_blend_space_2d` `animation_physics.create_aim_offset` `animation_physics.create_pose_library` `animation_physics.create_procedural_anim` |
| `animation_physics.create_animation_blueprint` | `animation_physics` | `create_animation_blueprint` | write | write | none | `animation_physics.create_animation_blueprint` `animation_physics.create_anim_blueprint` `animation_physics.create_animation_bp` |
| `animation_physics.create_control_rig` | `animation_physics` | `create_control_rig` | write | write | none | `animation_physics.create_control_rig` |
| `animation_physics.create_physical_material` | `animation_physics` | `create_physical_material` | write | write | none | `animation_physics.create_physical_material` |
| `animation_physics.create_pose_search_database` | `animation_physics` | `create_pose_search_database` | write | write | none | `animation_physics.create_pose_search_database` |
| `animation_physics.create_skeleton` | `animation_physics` | `create_skeleton` | write | write | none | `animation_physics.create_skeleton` |
| `animation_physics.edit_anim_graph` | `animation_physics` | `add_blend_node` | write | write | none | `animation_physics.edit_anim_graph` `animation_physics.add_blend_node` `animation_physics.add_cached_pose` `animation_physics.add_slot_node` `animation_physics.create_state_machine` `animation_physics.add_state_machine` `animation_physics.add_state` `animation_physics.add_transition` `animation_physics.set_transition_rules` `animation_physics.delete_transition` `animation_physics.create_blend_tree` |
| `animation_physics.edit_animation` | `animation_physics` | `add_bone_track` | write | write | none | `animation_physics.edit_animation` `animation_physics.add_bone_track` `animation_physics.set_bone_key` `animation_physics.set_curve_key` `animation_physics.add_notify` `animation_physics.add_notify_state` `animation_physics.add_sync_marker` `animation_physics.set_additive_settings` `animation_physics.set_root_motion_settings` `animation_physics.set_sequence_length` `animation_physics.set_play_rate` `animation_physics.add_footsteps` `animation_physics.add_aim_offset_sample` |
| `animation_physics.edit_blend_space` | `animation_physics` | `add_blend_sample` | write | write | none | `animation_physics.edit_blend_space` `animation_physics.add_blend_sample` `animation_physics.set_axis_settings` `animation_physics.set_interpolation_settings` `animation_physics.force_rebuild_blend_space` |
| `animation_physics.edit_control_rig` | `animation_physics` | `edit_control_rig` | write | write | none | `animation_physics.edit_control_rig` |
| `animation_physics.edit_montage` | `animation_physics` | `add_montage_notify` | write | write | none | `animation_physics.edit_montage` `animation_physics.add_montage_notify` `animation_physics.add_montage_section` `animation_physics.add_montage_slot` `animation_physics.link_sections` `animation_physics.set_blend_in` `animation_physics.set_blend_out` `animation_physics.set_section_timing` |
| `animation_physics.edit_morph_target` | `animation_physics` | `create_morph_target` | write | write | none | `animation_physics.edit_morph_target` `animation_physics.create_morph_target` `animation_physics.set_morph_target_deltas` `animation_physics.import_morph_targets` `animation_physics.set_morph_target_value` |
| `animation_physics.edit_physics_asset` | `animation_physics` | `create_physics_asset` | write | write | none | `animation_physics.edit_physics_asset` `animation_physics.create_physics_asset` `animation_physics.add_physics_body` `animation_physics.configure_physics_body` `animation_physics.modify_physics_body` `animation_physics.add_physics_constraint` `animation_physics.set_physics_constraint` `animation_physics.configure_constraint_limits` `animation_physics.set_physics_asset` |
| `animation_physics.edit_skeleton` | `animation_physics` | `add_bone` | write | write | none | `animation_physics.edit_skeleton` `animation_physics.add_bone` `animation_physics.rename_bone` `animation_physics.set_bone_parent` `animation_physics.set_bone_transform` `animation_physics.create_virtual_bone` |
| `animation_physics.edit_skin_weights` | `animation_physics` | `auto_skin_weights` | write | write | none | `animation_physics.edit_skin_weights` `animation_physics.auto_skin_weights` `animation_physics.set_vertex_weights` `animation_physics.copy_weights` `animation_physics.mirror_weights` `animation_physics.prune_weights` |
| `animation_physics.fit_skeleton` | `animation_physics` | `fit_skeleton` | write | write | none | `animation_physics.fit_skeleton` |
| `animation_physics.get_animation_info` | `animation_physics` | `get_animation_info` | read | read | none | `animation_physics.get_animation_info` |
| `animation_physics.get_chooser_table` | `animation_physics` | `get_chooser_table` | read | read | none | `animation_physics.get_chooser_table` |
| `animation_physics.get_control_rig` | `animation_physics` | `get_control_rig` | read | read | none | `animation_physics.get_control_rig` |
| `animation_physics.get_pose_search_database` | `animation_physics` | `get_pose_search_database` | read | read | none | `animation_physics.get_pose_search_database` |
| `animation_physics.get_skeleton_info` | `animation_physics` | `get_skeleton_info` | read | read | none | `animation_physics.get_skeleton_info` `animation_physics.list_bones` `animation_physics.list_sockets` `animation_physics.list_virtual_bones` `animation_physics.get_bone_transform` `animation_physics.list_morph_targets` `animation_physics.get_physics_asset_info` `animation_physics.list_physics_bodies` |
| `animation_physics.list_rig_units` | `animation_physics` | `list_rig_units` | read | read | none | `animation_physics.list_rig_units` |
| `animation_physics.make_cloth_asset` | `animation_physics` | `make_cloth_asset` | write | write | none | `animation_physics.make_cloth_asset` |
| `animation_physics.make_cloth_dataflow` | `animation_physics` | `make_cloth_dataflow` | write | write | none | `animation_physics.make_cloth_dataflow` |
| `animation_physics.make_customizable_object` | `animation_physics` | `make_customizable_object` | write | write | none | `animation_physics.make_customizable_object` |
| `animation_physics.make_destructible` | `animation_physics` | `make_destructible` | destructive | destructive | explicit | `animation_physics.make_destructible` |
| `animation_physics.make_flesh_asset` | `animation_physics` | `make_flesh_asset` | write | write | none | `animation_physics.make_flesh_asset` |
| `animation_physics.make_groom` | `animation_physics` | `make_groom` | write | write | none | `animation_physics.make_groom` |
| `animation_physics.make_lipsync` | `animation_physics` | `make_lipsync` | write | write | none | `animation_physics.make_lipsync` |
| `animation_physics.play_montage` | `animation_physics` | `play_montage` | write | write | none | `animation_physics.play_montage` `animation_physics.play_anim_montage` |
| `animation_physics.process_face_performance` | `animation_physics` | `process_face_performance` | write | write | none | `animation_physics.process_face_performance` |
| `animation_physics.prove_ragdoll` | `animation_physics` | `prove_ragdoll` | read | read | none | `animation_physics.prove_ragdoll` |
| `animation_physics.record_sim_cache` | `animation_physics` | `record_sim_cache` | write | write | none | `animation_physics.record_sim_cache` |
| `animation_physics.remove_skeleton_element` | `animation_physics` | `remove_bone` | destructive | destructive | explicit | `animation_physics.remove_skeleton_element` `animation_physics.remove_bone` `animation_physics.remove_socket` `animation_physics.remove_physics_body` `animation_physics.delete_virtual_bone` `animation_physics.delete_morph_target` |
| `animation_physics.retarget_facial_animation` | `animation_physics` | `retarget_facial_animation` | write | write | none | `animation_physics.retarget_facial_animation` |
| `animation_physics.setup_ik` | `animation_physics` | `setup_ik` | write | write | none | `animation_physics.setup_ik` `animation_physics.create_ik_rig` `animation_physics.create_ik_retargeter` `animation_physics.set_retarget_chain_mapping` |
| `animation_physics.setup_physics_simulation` | `animation_physics` | `setup_physics_simulation` | write | write | none | `animation_physics.setup_physics_simulation` |
| `animation_physics.setup_ragdoll` | `animation_physics` | `setup_ragdoll` | write | write | none | `animation_physics.setup_ragdoll` `animation_physics.activate_ragdoll` |
| `animation_physics.setup_retargeting` | `animation_physics` | `setup_retargeting` | write | write | none | `animation_physics.setup_retargeting` |
| `animation_physics.skin_mesh_to_skeleton` | `animation_physics` | `skin_mesh_to_skeleton` | write | write | none | `animation_physics.skin_mesh_to_skeleton` |
| `animation_physics.solve_skin_weights` | `animation_physics` | `solve_skin_weights` | write | write | none | `animation_physics.solve_skin_weights` |
| `animation_physics.test_collapse` | `animation_physics` | `test_collapse` | write | write | none | `animation_physics.test_collapse` |
| `animation_physics.verify_cloth_asset` | `animation_physics` | `verify_cloth_asset` | read | read | none | `animation_physics.verify_cloth_asset` |
| `animation_physics.verify_cloth_dataflow` | `animation_physics` | `verify_cloth_dataflow` | read | read | none | `animation_physics.verify_cloth_dataflow` |
| `animation_physics.verify_customizable_object` | `animation_physics` | `verify_customizable_object` | read | read | none | `animation_physics.verify_customizable_object` |
| `animation_physics.verify_destruction` | `animation_physics` | `verify_destruction` | read | read | none | `animation_physics.verify_destruction` |
| `animation_physics.verify_facial_animation` | `animation_physics` | `verify_facial_animation` | read | read | none | `animation_physics.verify_facial_animation` |
| `animation_physics.verify_flesh_asset` | `animation_physics` | `verify_flesh_asset` | read | read | none | `animation_physics.verify_flesh_asset` |
| `animation_physics.verify_groom` | `animation_physics` | `verify_groom` | read | read | none | `animation_physics.verify_groom` |
| `animation_physics.verify_rig_performance` | `animation_physics` | `verify_rig_performance` | read | read | none | `animation_physics.verify_rig_performance` |
| `animation_physics.verify_sim_cache` | `animation_physics` | `verify_sim_cache` | read | read | none | `animation_physics.verify_sim_cache` |
| `animation_physics.verify_stylized_rom` | `animation_physics` | `verify_stylized_rom` | read | read | none | `animation_physics.verify_stylized_rom` |
| `asset.acquire_asset_locks` | `manage_asset` | `acquire_asset_locks` | write | write | explicit | `manage_asset.acquire_asset_locks` |
| `asset.apply_graph_ir` | `manage_asset` | `apply_graph_ir` | write | write | explicit | `manage_asset.apply_graph_ir` |
| `asset.audit_import` | `manage_asset` | `audit_import` | read | read | none | `manage_asset.audit_import` |
| `asset.audit_localization` | `manage_asset` | `audit_localization` | read | read | none | `manage_asset.audit_localization` |
| `asset.audit_project` | `manage_asset` | `audit_project` | read | read | none | `manage_asset.audit_project` |
| `asset.bulk_delete` | `manage_asset` | `bulk_delete` | destructive | destructive | elevated | `manage_asset.bulk_delete` |
| `asset.calibrate_material_costs` | `manage_asset` | `calibrate_material_costs` | write | write | explicit | `manage_asset.calibrate_material_costs` |
| `asset.caption_assets` | `manage_asset` | `caption_assets` | write | write | none | `manage_asset.caption_assets` |
| `asset.clean_import` | `manage_asset` | `clean_import` | write | write | explicit | `manage_asset.clean_import` |
| `asset.create_data_asset` | `manage_asset` | `create_data_asset` | write | write | explicit | `manage_asset.create_data_asset` |
| `asset.create_folder` | `manage_asset` | `create_folder` | write | write | explicit | `manage_asset.create_folder` |
| `asset.create_render_target` | `manage_asset` | `manage_texture` | write | write | explicit | `manage_asset.create_render_target` |
| `asset.delete` | `manage_asset` | `delete` | destructive | destructive | elevated | `manage_asset.delete` `manage_asset.delete_asset` `manage_asset.delete_assets` |
| `asset.diff_graph_ir` | `manage_asset` | `diff_graph_ir` | read | read | none | `manage_asset.diff_graph_ir` |
| `asset.duplicate` | `manage_asset` | `duplicate` | write | write | explicit | `manage_asset.duplicate` `manage_asset.duplicate_asset` |
| `asset.edit_material_instance` | `manage_asset` | `add_material_parameter` | write | write | explicit | `manage_asset.edit_material_instance` `manage_asset.add_material_parameter` `manage_asset.reset_instance_parameters` `manage_asset.reparent_instance` |
| `asset.export_graph_ir` | `manage_asset` | `export_graph_ir` | read | read | none | `manage_asset.export_graph_ir` |
| `asset.export_mesh` | `manage_asset` | `export_mesh` | read | read | none | `manage_asset.export_mesh` |
| `asset.find_assets_like` | `manage_asset` | `find_assets_like` | read | read | none | `manage_asset.find_assets_like` |
| `asset.find_equivalent_materials` | `manage_asset` | `find_equivalent_materials` | read | read | none | `manage_asset.find_equivalent_materials` |
| `asset.harden_mesh` | `manage_asset` | `harden_mesh` | write | write | explicit | `manage_asset.harden_mesh` |
| `asset.import` | `manage_asset` | `import` | write | write | explicit | `manage_asset.import` |
| `asset.import_marketplace_asset` | `manage_asset` | `add_fab_asset_to_project` | write | write | explicit | `manage_asset.import_marketplace_asset` `manage_asset.add_fab_asset_to_project` `manage_asset.cancel_fab_import` `manage_asset.download_fab_asset` `manage_asset.import_megascans_asset` |
| `asset.inspect_asset` | `manage_asset` | `get_metadata` | read | read | none | `manage_asset.inspect_asset` `manage_asset.get_metadata` `manage_asset.get_dependencies` `manage_asset.get_asset_graph` `manage_asset.validate` `manage_asset.generate_report` `manage_asset.diff_asset` |
| `asset.list` | `manage_asset` | `list` | read | read | none | `manage_asset.list` `manage_asset.list_content_sources` `manage_asset.list_instances` |
| `asset.maintain_content` | `manage_asset` | `bulk_rename` | write | write | explicit | `manage_asset.maintain_content` `manage_asset.bulk_rename` `manage_asset.fixup_redirectors` `manage_asset.refresh_blueprints` `manage_asset.migrate_assets` |
| `asset.move` | `manage_asset` | `move` | write | write | explicit | `manage_asset.move` `manage_asset.move_asset` |
| `asset.nanite_rebuild_mesh` | `manage_asset` | `manage_render` | write | write | explicit | `manage_asset.nanite_rebuild_mesh` |
| `asset.open_usd_stage` | `manage_asset` | `open_usd_stage` | write | write | explicit | `manage_asset.open_usd_stage` |
| `asset.preflight_submit` | `manage_asset` | `preflight_submit` | read | read | none | `manage_asset.preflight_submit` |
| `asset.process_asset` | `manage_asset` | `generate_thumbnail` | write | write | explicit | `manage_asset.process_asset` `manage_asset.create_thumbnail` `manage_asset.generate_lods` `manage_asset.set_mesh_materials` `manage_asset.set_mesh_collision` `manage_asset.set_mesh_build_settings` |
| `asset.query_asset` | `manage_asset` | `exists` | read | read | none | `manage_asset.query_asset` `manage_asset.exists` `manage_asset.search_assets` `manage_asset.find_by_tag` `manage_asset.find_text` `manage_asset.analyze_graph` `manage_asset.get_material_stats` `manage_asset.get_source_control_state` |
| `asset.query_marketplace` | `manage_asset` | `get_fab_listing_details` | read | read | none | `manage_asset.query_marketplace` `manage_asset.get_fab_listing_details` `manage_asset.list_fab_downloads` `manage_asset.list_fab_library` `manage_asset.search_fab_listings` `manage_asset.list_megascans_library` `manage_asset.get_fab_import_status` |
| `asset.reimport` | `manage_asset` | `reimport` | write | write | explicit | `manage_asset.reimport` |
| `asset.release_asset_locks` | `manage_asset` | `release_asset_locks` | write | write | explicit | `manage_asset.release_asset_locks` |
| `asset.rename` | `manage_asset` | `rename` | write | write | explicit | `manage_asset.rename` `manage_asset.rename_asset` |
| `asset.set_metadata` | `manage_asset` | `set_metadata` | write | write | explicit | `manage_asset.set_metadata` `manage_asset.set_tags` |
| `asset.share_material_parents` | `manage_asset` | `share_material_parents` | write | write | explicit | `manage_asset.share_material_parents` |
| `asset.simplify_blueprint_graph` | `manage_asset` | `simplify_blueprint_graph` | write | write | explicit | `manage_asset.simplify_blueprint_graph` |
| `asset.simplify_material_graph` | `manage_asset` | `simplify_material_graph` | write | write | explicit | `manage_asset.simplify_material_graph` |
| `asset.source_control` | `manage_asset` | `source_control_checkout` | write | write | explicit | `manage_asset.source_control` `manage_asset.source_control_checkout` `manage_asset.source_control_submit` `manage_asset.source_control_enable` `manage_asset.source_control_init` `manage_asset.source_control_commit_all` |
| `asset.suggest_material_functions` | `manage_asset` | `suggest_material_functions` | read | read | none | `manage_asset.suggest_material_functions` |
| `asset.sync_usd_stage` | `manage_asset` | `sync_usd_stage` | write | write | explicit | `manage_asset.sync_usd_stage` |
| `asset.thumbnail_sheet` | `manage_asset` | `thumbnail_sheet` | read | read | none | `manage_asset.thumbnail_sheet` |
| `asset.verify_asset_locks` | `manage_asset` | `verify_asset_locks` | read | read | none | `manage_asset.verify_asset_locks` |
| `asset.verify_usd` | `manage_asset` | `verify_usd` | read | read | none | `manage_asset.verify_usd` |
| `blueprint.add_behaviour` | `manage_blueprint` | `add_health` | write | write | none | `manage_blueprint.add_behaviour` `manage_blueprint.add_health` `manage_blueprint.add_damage_on_touch` `manage_blueprint.add_pickup` `manage_blueprint.add_sprint` `manage_blueprint.add_shoot` `manage_blueprint.add_chase` `manage_blueprint.add_patrol` `manage_blueprint.add_turret` `manage_blueprint.add_stomp` `manage_blueprint.add_explosive` `manage_blueprint.add_moving_platform` `manage_blueprint.add_controls` `manage_blueprint.add_respawn` `manage_blueprint.add_goal` `manage_blueprint.add_launch_pad` `manage_blueprint.add_teleporter` `manage_blueprint.add_falling_platform` `manage_blueprint.add_countdown` `manage_blueprint.add_spawner` `manage_blueprint.add_dash` `manage_blueprint.add_sound_trigger` `manage_blueprint.add_sequence_trigger` `manage_blueprint.add_health_hud` `manage_blueprint.add_counter_hud` `manage_blueprint.add_hint` `manage_blueprint.add_game_over` |
| `blueprint.add_content_widget` | `manage_blueprint` | `add_text_block` | write | write | none | `manage_blueprint.add_content_widget` `manage_blueprint.add_text_block` `manage_blueprint.add_rich_text_block` `manage_blueprint.add_image` `manage_blueprint.add_button` `manage_blueprint.add_check_box` `manage_blueprint.add_combo_box` `manage_blueprint.add_slider` `manage_blueprint.add_spin_box` `manage_blueprint.add_progress_bar` `manage_blueprint.add_text_input` `manage_blueprint.add_list_view` `manage_blueprint.add_tree_view` `manage_blueprint.add_widget_component` |
| `blueprint.add_function` | `manage_blueprint` | `add_function` | write | write | none | `manage_blueprint.add_function` `manage_blueprint.add_event` |
| `blueprint.add_game_widget` | `manage_blueprint` | `add_health_bar` | write | write | none | `manage_blueprint.add_game_widget` `manage_blueprint.add_health_bar` `manage_blueprint.add_ammo_counter` `manage_blueprint.add_crosshair` `manage_blueprint.add_minimap` `manage_blueprint.add_compass` `manage_blueprint.add_damage_indicator` `manage_blueprint.add_interaction_prompt` `manage_blueprint.add_objective_tracker` `manage_blueprint.add_quest_tracker` |
| `blueprint.add_panel_widget` | `manage_blueprint` | `add_canvas_panel` | write | write | none | `manage_blueprint.add_panel_widget` `manage_blueprint.add_canvas_panel` `manage_blueprint.add_overlay` `manage_blueprint.add_vertical_box` `manage_blueprint.add_horizontal_box` `manage_blueprint.add_grid_panel` `manage_blueprint.add_uniform_grid` `manage_blueprint.add_wrap_box` `manage_blueprint.add_border` `manage_blueprint.add_scroll_box` `manage_blueprint.add_size_box` `manage_blueprint.add_scale_box` `manage_blueprint.add_spacer` `manage_blueprint.add_safe_zone` `manage_blueprint.add_widget_switcher` `manage_blueprint.add_widget_tree` |
| `blueprint.add_widget_viewmodel` | `manage_blueprint` | `add_widget_viewmodel` | write | write | none | `manage_blueprint.add_widget_viewmodel` |
| `blueprint.arrange_widgets` | `manage_blueprint` | `arrange_widgets` | write | write | none | `manage_blueprint.arrange_widgets` |
| `blueprint.audit_diegetic_hud` | `manage_blueprint` | `audit_diegetic_hud` | read | read | none | `manage_blueprint.audit_diegetic_hud` |
| `blueprint.audit_digital_twin` | `manage_blueprint` | `audit_digital_twin` | read | read | none | `manage_blueprint.audit_digital_twin` |
| `blueprint.audit_ui_theme` | `manage_blueprint` | `audit_ui_theme` | read | read | none | `manage_blueprint.audit_ui_theme` |
| `blueprint.audit_vertical_slice` | `manage_blueprint` | `audit_vertical_slice` | read | read | none | `manage_blueprint.audit_vertical_slice` |
| `blueprint.audit_wanted_system` | `manage_blueprint` | `audit_wanted_system` | read | read | none | `manage_blueprint.audit_wanted_system` |
| `blueprint.audit_widget` | `manage_blueprint` | `audit_widget` | read | read | none | `manage_blueprint.audit_widget` |
| `blueprint.bind_widget` | `manage_blueprint` | `bind_text` | write | write | none | `manage_blueprint.bind_widget` `manage_blueprint.bind_text` `manage_blueprint.bind_color` `manage_blueprint.bind_enabled` `manage_blueprint.bind_percent` `manage_blueprint.bind_visibility` `manage_blueprint.bind_on_clicked` `manage_blueprint.bind_on_hovered` `manage_blueprint.bind_on_value_changed` `manage_blueprint.bind_localized_text` `manage_blueprint.set_localization_key` |
| `blueprint.bind_widget_viewmodel` | `manage_blueprint` | `bind_widget_viewmodel` | write | write | none | `manage_blueprint.bind_widget_viewmodel` |
| `blueprint.compile` | `manage_blueprint` | `compile` | write | write | none | `manage_blueprint.compile` |
| `blueprint.compile_diegetic_hud` | `manage_blueprint` | `compile_diegetic_hud` | write | write | none | `manage_blueprint.compile_diegetic_hud` |
| `blueprint.compile_digital_twin` | `manage_blueprint` | `compile_digital_twin` | write | write | none | `manage_blueprint.compile_digital_twin` |
| `blueprint.compile_ui_theme` | `manage_blueprint` | `compile_ui_theme` | write | write | none | `manage_blueprint.compile_ui_theme` |
| `blueprint.compile_vertical_slice` | `manage_blueprint` | `compile_vertical_slice` | write | write | none | `manage_blueprint.compile_vertical_slice` |
| `blueprint.compile_wanted_system` | `manage_blueprint` | `compile_wanted_system` | write | write | none | `manage_blueprint.compile_wanted_system` |
| `blueprint.convert_actors_to_blueprint` | `manage_blueprint` | `convert_actors_to_blueprint` | destructive | destructive | explicit | `manage_blueprint.convert_actors_to_blueprint` |
| `blueprint.create` | `manage_blueprint` | `create` | write | write | none | `manage_blueprint.create` `manage_blueprint.create_blueprint` `manage_blueprint.ensure_exists` |
| `blueprint.create_widget_template` | `manage_blueprint` | `create_main_menu` | write | write | none | `manage_blueprint.create_widget_template` `manage_blueprint.create_main_menu` `manage_blueprint.create_pause_menu` `manage_blueprint.create_settings_menu` `manage_blueprint.create_loading_screen` `manage_blueprint.create_hud_widget` `manage_blueprint.create_dialog_widget` `manage_blueprint.create_inventory_ui` `manage_blueprint.create_radial_menu` `manage_blueprint.create_credits_screen` `manage_blueprint.create_shop_ui` |
| `blueprint.delete_animation` | `manage_blueprint` | `delete_animation` | destructive | destructive | explicit | `manage_blueprint.delete_animation` |
| `blueprint.delete_node` | `manage_blueprint` | `delete_node` | destructive | destructive | explicit | `manage_blueprint.delete_node` `manage_blueprint.break_pin_links` |
| `blueprint.duplicate_widget` | `manage_blueprint` | `duplicate_widget` | write | write | none | `manage_blueprint.duplicate_widget` |
| `blueprint.edit_graph` | `manage_blueprint` | `add_node` | write | write | none | `manage_blueprint.edit_graph` `manage_blueprint.add_node` `manage_blueprint.create_node` `manage_blueprint.create_reroute_node` `manage_blueprint.create_struct_make_break_nodes` `manage_blueprint.connect_pins` `manage_blueprint.set_node_property` `manage_blueprint.set_pin_default_value` `manage_blueprint.add_construction_script` `manage_blueprint.arrange_nodes` `manage_blueprint.build_graph` `manage_blueprint.connect_nodes` |
| `blueprint.edit_scs` | `manage_blueprint` | `add_scs_component` | write | write | none | `manage_blueprint.edit_scs` `manage_blueprint.add_scs_component` `manage_blueprint.add_component` `manage_blueprint.modify_scs` `manage_blueprint.reparent_scs_component` `manage_blueprint.set_scs_property` `manage_blueprint.set_scs_transform` |
| `blueprint.edit_timeline` | `manage_blueprint` | `edit_timeline` | write | write | none | `manage_blueprint.edit_timeline` |
| `blueprint.edit_variable` | `manage_blueprint` | `add_variable` | write | write | none | `manage_blueprint.edit_variable` `manage_blueprint.add_variable` `manage_blueprint.rename_variable` `manage_blueprint.set_variable_metadata` `manage_blueprint.set_metadata` `manage_blueprint.set_default` `manage_blueprint.set_variable_type` `manage_blueprint.set_variable_flags` |
| `blueprint.edit_widget_animation` | `manage_blueprint` | `create_widget_animation` | write | write | none | `manage_blueprint.edit_widget_animation` `manage_blueprint.create_widget_animation` `manage_blueprint.add_animation_track` `manage_blueprint.add_animation_keyframe` |
| `blueprint.edit_widget_blueprint` | `manage_blueprint` | `create_widget_blueprint` | write | write | none | `manage_blueprint.edit_widget_blueprint` `manage_blueprint.create_widget_blueprint` `manage_blueprint.set_widget_parent_class` `manage_blueprint.rename_widget` `manage_blueprint.reparent_widget` |
| `blueprint.explain_function` | `manage_blueprint` | `explain_function` | read | read | none | `manage_blueprint.explain_function` |
| `blueprint.explain_variable` | `manage_blueprint` | `explain_variable` | read | read | none | `manage_blueprint.explain_variable` |
| `blueprint.get_blueprint` | `manage_blueprint` | `get_blueprint` | read | read | none | `manage_blueprint.get_blueprint` `manage_blueprint.get` |
| `blueprint.get_scs` | `manage_blueprint` | `get_scs` | read | read | none | `manage_blueprint.get_scs` |
| `blueprint.get_widget_animation` | `manage_blueprint` | `get_widget_animation` | read | read | none | `manage_blueprint.get_widget_animation` |
| `blueprint.get_widget_info` | `manage_blueprint` | `get_widget_info` | read | read | none | `manage_blueprint.get_widget_info` `manage_blueprint.get_widget_slot_info` |
| `blueprint.implement_interface` | `manage_blueprint` | `implement_interface` | write | write | none | `manage_blueprint.implement_interface` |
| `blueprint.inspect_graph` | `manage_blueprint` | `get_graph_details` | read | read | none | `manage_blueprint.inspect_graph` `manage_blueprint.get_graph_details` `manage_blueprint.get_node_details` `manage_blueprint.get_pin_details` `manage_blueprint.list_node_types` `manage_blueprint.find_functions` |
| `blueprint.lint_blueprint` | `manage_blueprint` | `lint_blueprint` | read | read | none | `manage_blueprint.lint_blueprint` |
| `blueprint.list_viewmodels` | `manage_blueprint` | `list_viewmodels` | read | read | none | `manage_blueprint.list_viewmodels` |
| `blueprint.preview_widget` | `manage_blueprint` | `preview_widget` | read | read | none | `manage_blueprint.preview_widget` |
| `blueprint.probe_handle` | `manage_blueprint` | `probe_handle` | read | read | none | `manage_blueprint.probe_handle` |
| `blueprint.read_graph_as_code` | `manage_blueprint` | `read_graph_as_code` | read | read | none | `manage_blueprint.read_graph_as_code` |
| `blueprint.read_widget_viewmodels` | `manage_blueprint` | `read_widget_viewmodels` | read | read | none | `manage_blueprint.read_widget_viewmodels` |
| `blueprint.remove_function` | `manage_blueprint` | `remove_function` | destructive | destructive | explicit | `manage_blueprint.remove_function` `manage_blueprint.remove_event` |
| `blueprint.remove_scs_component` | `manage_blueprint` | `remove_scs_component` | destructive | destructive | explicit | `manage_blueprint.remove_scs_component` |
| `blueprint.remove_variable` | `manage_blueprint` | `remove_variable` | destructive | destructive | explicit | `manage_blueprint.remove_variable` |
| `blueprint.remove_widget` | `manage_blueprint` | `remove_widget` | destructive | destructive | explicit | `manage_blueprint.remove_widget` |
| `blueprint.remove_widget_viewmodel` | `manage_blueprint` | `remove_widget_viewmodel` | destructive | destructive | explicit | `manage_blueprint.remove_widget_viewmodel` |
| `blueprint.set_blueprint_parent_class` | `manage_blueprint` | `set_blueprint_parent_class` | write | write | none | `manage_blueprint.set_blueprint_parent_class` |
| `blueprint.set_field_notify` | `manage_blueprint` | `set_field_notify` | write | write | none | `manage_blueprint.set_field_notify` |
| `blueprint.set_font` | `manage_blueprint` | `set_font` | write | write | none | `manage_blueprint.set_font` `manage_blueprint.set_margin` |
| `blueprint.set_widget_layout` | `manage_blueprint` | `set_anchor` | write | write | none | `manage_blueprint.set_widget_layout` `manage_blueprint.set_anchor` `manage_blueprint.set_position` `manage_blueprint.set_size` `manage_blueprint.set_alignment` `manage_blueprint.set_padding` `manage_blueprint.set_z_order` `manage_blueprint.set_visibility` `manage_blueprint.set_clipping` `manage_blueprint.set_render_transform` `manage_blueprint.set_style` |
| `blueprint.slice_function` | `manage_blueprint` | `slice_function` | read | read | none | `manage_blueprint.slice_function` |
| `blueprint.slice_variable` | `manage_blueprint` | `slice_variable` | read | read | none | `manage_blueprint.slice_variable` |
| `blueprint.write_graph_from_code` | `manage_blueprint` | `write_graph_from_code` | write | write | none | `manage_blueprint.write_graph_from_code` |
| `build_environment.add_foliage` | `build_environment` | `add_foliage` | write | write | none | `build_environment.add_foliage` `build_environment.add_foliage_instances` `build_environment.paint_foliage` |
| `build_environment.assemble_modules` | `build_environment` | `assemble_modules` | write | write | none | `build_environment.assemble_modules` |
| `build_environment.audit_archviz_views` | `build_environment` | `audit_archviz_views` | read | read | none | `build_environment.audit_archviz_views` |
| `build_environment.audit_building` | `build_environment` | `audit_building` | read | read | none | `build_environment.audit_building` |
| `build_environment.audit_decals` | `build_environment` | `audit_decals` | read | read | none | `build_environment.audit_decals` |
| `build_environment.audit_glass` | `build_environment` | `audit_glass` | read | read | none | `build_environment.audit_glass` |
| `build_environment.audit_interior` | `build_environment` | `audit_interior` | read | read | none | `build_environment.audit_interior` |
| `build_environment.audit_lighting_mood` | `build_environment` | `audit_lighting_mood` | read | read | none | `build_environment.audit_lighting_mood` |
| `build_environment.audit_measured_material` | `build_environment` | `audit_measured_material` | read | read | none | `build_environment.audit_measured_material` |
| `build_environment.audit_terrain` | `build_environment` | `audit_terrain` | read | read | none | `build_environment.audit_terrain` |
| `build_environment.audit_toon_look` | `build_environment` | `audit_toon_look` | read | read | none | `build_environment.audit_toon_look` |
| `build_environment.audit_vegetation` | `build_environment` | `audit_vegetation` | read | read | none | `build_environment.audit_vegetation` |
| `build_environment.audit_volumetric_lighting` | `build_environment` | `audit_volumetric_lighting` | read | read | none | `build_environment.audit_volumetric_lighting` |
| `build_environment.audit_weather_cycle` | `build_environment` | `audit_weather_cycle` | read | read | none | `build_environment.audit_weather_cycle` |
| `build_environment.bake_lightmap` | `build_environment` | `bake_lightmap` | write | write | none | `build_environment.bake_lightmap` |
| `build_environment.build_lane_graph` | `build_environment` | `build_lane_graph` | write | write | none | `build_environment.build_lane_graph` |
| `build_environment.build_lighting` | `build_environment` | `build_lighting` | write | write | none | `build_environment.build_lighting` |
| `build_environment.compile_archviz_views` | `build_environment` | `compile_archviz_views` | write | write | none | `build_environment.compile_archviz_views` |
| `build_environment.compile_building` | `build_environment` | `compile_building` | write | write | none | `build_environment.compile_building` |
| `build_environment.compile_city_block` | `build_environment` | `compile_city_block` | write | write | none | `build_environment.compile_city_block` |
| `build_environment.compile_floor_plan` | `build_environment` | `compile_floor_plan` | write | write | none | `build_environment.compile_floor_plan` |
| `build_environment.compile_glass` | `build_environment` | `compile_glass` | write | write | none | `build_environment.compile_glass` |
| `build_environment.compile_interior` | `build_environment` | `compile_interior` | write | write | none | `build_environment.compile_interior` |
| `build_environment.compile_lighting_mood` | `build_environment` | `compile_lighting_mood` | write | write | none | `build_environment.compile_lighting_mood` |
| `build_environment.compile_measured_material` | `build_environment` | `compile_measured_material` | write | write | none | `build_environment.compile_measured_material` |
| `build_environment.compile_terrain` | `build_environment` | `compile_terrain` | write | write | none | `build_environment.compile_terrain` |
| `build_environment.compile_toon_look` | `build_environment` | `compile_toon_look` | write | write | none | `build_environment.compile_toon_look` |
| `build_environment.compile_vegetation` | `build_environment` | `compile_vegetation` | write | write | none | `build_environment.compile_vegetation` |
| `build_environment.compile_volumetric_lighting` | `build_environment` | `compile_volumetric_lighting` | write | write | none | `build_environment.compile_volumetric_lighting` |
| `build_environment.compile_weather_cycle` | `build_environment` | `compile_weather_cycle` | write | write | none | `build_environment.compile_weather_cycle` |
| `build_environment.compile_weathering` | `build_environment` | `compile_weathering` | write | write | none | `build_environment.compile_weathering` |
| `build_environment.configure_atmosphere` | `build_environment` | `configure_sky_atmosphere` | write | write | none | `build_environment.configure_atmosphere` `build_environment.configure_sky_atmosphere` `build_environment.configure_sky_light` `build_environment.configure_sun_position` `build_environment.configure_directional_light_atmosphere` `build_environment.configure_exponential_height_fog` `build_environment.configure_volumetric_cloud` `build_environment.set_time_of_day` `build_environment.configure_sky_color_curve` `build_environment.configure_light_color_curve` |
| `build_environment.configure_foliage` | `build_environment` | `configure_foliage_mesh` | write | write | none | `build_environment.configure_foliage` `build_environment.configure_foliage_mesh` `build_environment.configure_foliage_placement` `build_environment.configure_foliage_collision` `build_environment.configure_foliage_culling` `build_environment.configure_foliage_lod` |
| `build_environment.configure_lighting` | `build_environment` | `configure_shadows` | write | write | none | `build_environment.configure_lighting` `build_environment.configure_shadows` `build_environment.set_ambient_occlusion` `build_environment.set_exposure` `build_environment.setup_global_illumination` `build_environment.setup_volumetric_fog` |
| `build_environment.configure_lightmass` | `build_environment` | `configure_lightmass_settings` | write | write | none | `build_environment.configure_lightmass` `build_environment.configure_lightmass_settings` `build_environment.build_lighting_quality` `build_environment.configure_indirect_lighting_cache` |
| `build_environment.configure_post_process` | `build_environment` | `configure_bloom` | write | write | none | `build_environment.configure_post_process` `build_environment.configure_bloom` `build_environment.set_bloom_intensity` `build_environment.set_bloom_threshold` `build_environment.configure_exposure` `build_environment.set_exposure_compensation` `build_environment.set_exposure_method` `build_environment.set_exposure_min_max` `build_environment.configure_dof` `build_environment.set_dof_method` `build_environment.set_focal_distance` `build_environment.set_aperture` `build_environment.configure_bokeh` `build_environment.configure_motion_blur` `build_environment.set_motion_blur_amount` `build_environment.set_motion_blur_max` `build_environment.configure_tonemapper` `build_environment.set_tonemapper_type` `build_environment.set_pp_color_grading` `build_environment.set_pp_lut` `build_environment.set_pp_white_balance` `build_environment.configure_vignette` `build_environment.configure_grain` `build_environment.configure_chromatic_aberration` `build_environment.configure_lens_flare` `build_environment.configure_ssao` `build_environment.configure_gtao` `build_environment.configure_ssr_settings` `build_environment.configure_lumen_reflection_settings` `build_environment.configure_screen_percentage` `build_environment.configure_pp_blend` |
| `build_environment.configure_ray_tracing` | `build_environment` | `configure_ray_traced_ao` | write | write | none | `build_environment.configure_ray_tracing` `build_environment.configure_ray_traced_ao` `build_environment.configure_ray_traced_gi` `build_environment.configure_ray_traced_reflections` `build_environment.configure_ray_traced_shadows` `build_environment.configure_path_tracing` |
| `build_environment.configure_scene_capture` | `build_environment` | `assign_render_target` | write | write | none | `build_environment.configure_scene_capture` `build_environment.assign_render_target` `build_environment.configure_capture_source` `build_environment.configure_capture_resolution` `build_environment.configure_capture_offset` `build_environment.configure_planar_reflection` `build_environment.configure_reflection_capture_resolution` `build_environment.capture_scene` `build_environment.recapture_scene` |
| `build_environment.configure_spline_meshes` | `build_environment` | `set_spline_mesh_asset` | write | write | none | `build_environment.configure_spline_meshes` `build_environment.set_spline_mesh_asset` `build_environment.set_spline_mesh_material` `build_environment.configure_spline_mesh_axis` `build_environment.configure_mesh_spacing` `build_environment.configure_mesh_randomization` `build_environment.scatter_meshes_along_spline` |
| `build_environment.configure_upscaler` | `build_environment` | `configure_upscaler` | write | write | none | `build_environment.configure_upscaler` |
| `build_environment.configure_water` | `build_environment` | `configure_water_waves` | write | write | none | `build_environment.configure_water` `build_environment.configure_water_waves` `build_environment.configure_water_material` `build_environment.configure_water_collision` |
| `build_environment.configure_weather` | `build_environment` | `configure_rain_particles` | write | write | none | `build_environment.configure_weather` `build_environment.configure_rain_particles` `build_environment.configure_snow_particles` `build_environment.configure_lightning` `build_environment.configure_wind` |
| `build_environment.create_atmosphere_actor` | `build_environment` | `create_sky_sphere` | write | write | none | `build_environment.create_atmosphere_actor` `build_environment.create_sky_sphere` `build_environment.create_fog_volume` `build_environment.create_time_of_day_system` |
| `build_environment.create_buoyancy_component` | `build_environment` | `create_buoyancy_component` | write | write | none | `build_environment.create_buoyancy_component` |
| `build_environment.create_capture_actor` | `build_environment` | `create_scene_capture_2d` | write | write | none | `build_environment.create_capture_actor` `build_environment.create_scene_capture_2d` `build_environment.create_scene_capture_cube` `build_environment.create_sphere_reflection_capture` `build_environment.create_box_reflection_capture` `build_environment.create_planar_reflection` |
| `build_environment.create_foliage_type` | `build_environment` | `add_foliage_type` | write | write | none | `build_environment.create_foliage_type` `build_environment.create_procedural_foliage` |
| `build_environment.create_landscape` | `build_environment` | `create_landscape` | write | write | none | `build_environment.create_landscape` `build_environment.create_landscape_grass_type` |
| `build_environment.create_landscape_asset` | `build_environment` | `create_landscape_layer_info` | write | write | none | `build_environment.create_landscape_asset` `build_environment.create_landscape_layer_info` `build_environment.create_landscape_streaming_proxy` |
| `build_environment.create_light` | `build_environment` | `create_light` | write | write | none | `build_environment.create_light` `build_environment.create_dynamic_light` `build_environment.spawn_light` |
| `build_environment.create_lighting_setup` | `build_environment` | `create_lighting_enabled_level` | write | write | none | `build_environment.create_lighting_setup` `build_environment.create_lighting_enabled_level` `build_environment.create_lightmass_volume` |
| `build_environment.create_procedural_terrain` | `build_environment` | `create_procedural_terrain` | write | write | none | `build_environment.create_procedural_terrain` |
| `build_environment.create_sky_light` | `build_environment` | `create_sky_light` | write | write | none | `build_environment.create_sky_light` `build_environment.ensure_single_sky_light` `build_environment.spawn_sky_light` |
| `build_environment.create_spline` | `build_environment` | `create_spline_actor` | write | write | none | `build_environment.create_spline` `build_environment.create_spline_actor` `build_environment.create_spline_mesh_component` `build_environment.create_road_spline` `build_environment.create_wall_spline` `build_environment.create_fence_spline` `build_environment.create_pipe_spline` `build_environment.create_cable_spline` `build_environment.create_river_spline` |
| `build_environment.create_water_body` | `build_environment` | `create_water_body_ocean` | write | write | none | `build_environment.create_water_body` `build_environment.create_water_body_ocean` `build_environment.create_water_body_lake` `build_environment.create_water_body_river` `build_environment.create_water_body_custom` |
| `build_environment.create_weather_system` | `build_environment` | `create_weather_system` | write | write | none | `build_environment.create_weather_system` |
| `build_environment.delete` | `build_environment` | `delete` | destructive | destructive | explicit | `build_environment.delete` |
| `build_environment.edit_landscape` | `build_environment` | `paint_landscape` | write | write | none | `build_environment.edit_landscape` `build_environment.paint_landscape` `build_environment.paint_landscape_layer` `build_environment.import_heightmap` `build_environment.configure_landscape_lod` `build_environment.configure_landscape_material` `build_environment.configure_landscape_splines` `build_environment.generate_lods` |
| `build_environment.edit_spline` | `build_environment` | `add_spline_point` | write | write | none | `build_environment.edit_spline` `build_environment.add_spline_point` `build_environment.set_spline_point_position` `build_environment.set_spline_point_rotation` `build_environment.set_spline_point_scale` `build_environment.set_spline_point_tangents` `build_environment.set_spline_type` |
| `build_environment.erode_landscape` | `build_environment` | `erode_landscape` | write | write | none | `build_environment.erode_landscape` |
| `build_environment.export_heightmap` | `build_environment` | `export_heightmap` | write | write | none | `build_environment.export_heightmap` |
| `build_environment.export_snapshot` | `build_environment` | `export_snapshot` | read | read | none | `build_environment.export_snapshot` |
| `build_environment.fit_buoyancy` | `build_environment` | `fit_buoyancy` | write | write | none | `build_environment.fit_buoyancy` |
| `build_environment.generate_rivers` | `build_environment` | `generate_rivers` | write | write | none | `build_environment.generate_rivers` |
| `build_environment.get_foliage_instances` | `build_environment` | `get_foliage_instances` | read | read | none | `build_environment.get_foliage_instances` |
| `build_environment.get_splines_info` | `build_environment` | `get_splines_info` | read | read | none | `build_environment.get_splines_info` |
| `build_environment.import_snapshot` | `build_environment` | `import_snapshot` | write | write | none | `build_environment.import_snapshot` |
| `build_environment.list_light_types` | `build_environment` | `list_light_types` | read | read | none | `build_environment.list_light_types` |
| `build_environment.paint_foliage_instances` | `build_environment` | `paint_foliage_instances` | write | write | none | `build_environment.paint_foliage_instances` |
| `build_environment.place_decals` | `build_environment` | `place_decals` | write | write | none | `build_environment.place_decals` |
| `build_environment.plan_road` | `build_environment` | `plan_road` | read | read | none | `build_environment.plan_road` |
| `build_environment.plan_road_network` | `build_environment` | `plan_road_network` | read | read | none | `build_environment.plan_road_network` |
| `build_environment.populate_lanes` | `build_environment` | `populate_lanes` | write | write | none | `build_environment.populate_lanes` |
| `build_environment.predict_streaming` | `build_environment` | `predict_streaming` | read | read | none | `build_environment.predict_streaming` |
| `build_environment.remove_foliage` | `build_environment` | `remove_foliage` | destructive | destructive | explicit | `build_environment.remove_foliage` `build_environment.remove_foliage_instances` |
| `build_environment.remove_spline_point` | `build_environment` | `remove_spline_point` | destructive | destructive | explicit | `build_environment.remove_spline_point` |
| `build_environment.sculpt` | `build_environment` | `sculpt_landscape` | write | write | none | `build_environment.sculpt` `build_environment.modify_heightmap` `build_environment.set_landscape_material` `build_environment.sculpt_landscape` |
| `build_environment.set_light_channel` | `build_environment` | `set_light_channel` | write | write | none | `build_environment.set_light_channel` `build_environment.set_actor_light_channel` |
| `build_environment.setup_swimming` | `build_environment` | `setup_swimming` | write | write | none | `build_environment.setup_swimming` |
| `build_environment.simulate_traffic` | `build_environment` | `simulate_traffic` | read | read | none | `build_environment.simulate_traffic` |
| `build_environment.verify_lane_agents` | `build_environment` | `verify_lane_agents` | read | read | none | `build_environment.verify_lane_agents` |
| `build_environment.verify_lane_graph` | `build_environment` | `verify_lane_graph` | read | read | none | `build_environment.verify_lane_graph` |
| `build_environment.verify_underwater` | `build_environment` | `verify_underwater` | read | read | none | `build_environment.verify_underwater` |
| `build_environment.verify_upscaler` | `build_environment` | `verify_upscaler` | read | read | none | `build_environment.verify_upscaler` |
| `build_environment.verify_water` | `build_environment` | `verify_water` | read | read | none | `build_environment.verify_water` |
| `control_actor.add_tag` | `control_actor` | `add_tag` | write | write | none | `control_actor.add_tag` `control_actor.remove_tag` |
| `control_actor.align_actors` | `control_actor` | `align_actors` | write | write | none | `control_actor.align_actors` |
| `control_actor.apply_force` | `control_actor` | `apply_force` | write | write | none | `control_actor.apply_force` |
| `control_actor.arrange_by_relations` | `control_actor` | `arrange_by_relations` | write | write | none | `control_actor.arrange_by_relations` |
| `control_actor.attach` | `control_actor` | `attach` | write | write | none | `control_actor.attach` `control_actor.attach_actor` |
| `control_actor.audit_placement` | `control_actor` | `audit_placement` | read | read | none | `control_actor.audit_placement` |
| `control_actor.call_actor_function` | `control_actor` | `call_actor_function` | destructive | destructive | elevated | `control_actor.call_actor_function` |
| `control_actor.create_snapshot` | `control_actor` | `create_snapshot` | read | read | none | `control_actor.create_snapshot` |
| `control_actor.delete` | `control_actor` | `delete` | destructive | destructive | explicit | `control_actor.delete` `control_actor.delete_by_tag` `control_actor.destroy_actor` |
| `control_actor.describe_relations` | `control_actor` | `describe_relations` | read | read | none | `control_actor.describe_relations` |
| `control_actor.detach` | `control_actor` | `detach` | write | write | none | `control_actor.detach` `control_actor.detach_actor` |
| `control_actor.distribute_actors` | `control_actor` | `distribute_actors` | write | write | none | `control_actor.distribute_actors` |
| `control_actor.duplicate` | `control_actor` | `duplicate` | write | write | none | `control_actor.duplicate` |
| `control_actor.edit_component` | `control_actor` | `add_component` | write | write | none | `control_actor.edit_component` `control_actor.add_component` `control_actor.remove_component` `control_actor.set_component_property` `control_actor.set_component_properties` `control_actor.set_light_flicker` `control_actor.set_component_instances` |
| `control_actor.find` | `control_actor` | `find_by_class` | read | read | none | `control_actor.find` `control_actor.find_by_class` `control_actor.find_by_name` `control_actor.find_by_mesh` `control_actor.find_by_material` `control_actor.find_actors_by_class` `control_actor.find_actors_by_name` |
| `control_actor.find_by_tag` | `control_actor` | `find_by_tag` | read | read | none | `control_actor.find_by_tag` `control_actor.find_actors_by_tag` |
| `control_actor.fix_coplanar` | `control_actor` | `fix_coplanar` | write | write | none | `control_actor.fix_coplanar` |
| `control_actor.fix_placement` | `control_actor` | `fix_placement` | write | write | none | `control_actor.fix_placement` |
| `control_actor.get_component_property` | `control_actor` | `get_component_property` | read | read | none | `control_actor.get_component_property` |
| `control_actor.get_components` | `control_actor` | `get_components` | read | read | none | `control_actor.get_components` `control_actor.get_actor_bounds` `control_actor.get_actor_components` |
| `control_actor.get_transform` | `control_actor` | `get_transform` | read | read | none | `control_actor.get_transform` `control_actor.sample_motion` `control_actor.get_actor_transform` |
| `control_actor.group_actors` | `control_actor` | `group_actors` | write | write | none | `control_actor.group_actors` |
| `control_actor.learn_layout_style` | `control_actor` | `learn_layout_style` | write | write | none | `control_actor.learn_layout_style` |
| `control_actor.list` | `control_actor` | `list` | read | read | none | `control_actor.list` |
| `control_actor.lock_actors` | `control_actor` | `lock_actors` | write | write | none | `control_actor.lock_actors` |
| `control_actor.randomize_transforms` | `control_actor` | `randomize_transforms` | write | write | none | `control_actor.randomize_transforms` |
| `control_actor.rename` | `control_actor` | `rename` | write | write | none | `control_actor.rename` |
| `control_actor.replace_actors` | `control_actor` | `replace_actors` | destructive | destructive | explicit | `control_actor.replace_actors` |
| `control_actor.set_actor_collision` | `control_actor` | `set_actor_collision` | write | write | none | `control_actor.set_actor_collision` |
| `control_actor.set_blueprint_variables` | `control_actor` | `set_blueprint_variables` | write | write | none | `control_actor.set_blueprint_variables` |
| `control_actor.set_folder` | `control_actor` | `set_folder` | write | write | none | `control_actor.set_folder` |
| `control_actor.set_material` | `control_actor` | `set_material` | write | write | none | `control_actor.set_material` `control_actor.apply_material` `control_actor.set_actor_material` |
| `control_actor.set_transform` | `control_actor` | `set_transform` | write | write | none | `control_actor.set_transform` `control_actor.set_actor_location` `control_actor.set_actor_rotation` `control_actor.set_actor_scale` `control_actor.teleport_actor` `control_actor.set_actor_transform` |
| `control_actor.set_visibility` | `control_actor` | `set_visibility` | write | write | none | `control_actor.set_visibility` `control_actor.set_actor_visible` |
| `control_actor.settle_physics` | `control_actor` | `settle_physics` | write | write | none | `control_actor.settle_physics` |
| `control_actor.snap_to_grid` | `control_actor` | `snap_to_grid` | write | write | none | `control_actor.snap_to_grid` |
| `control_actor.spawn` | `control_actor` | `spawn` | write | write | none | `control_actor.spawn` `control_actor.spawn_blueprint` `control_actor.spawn_batch` `control_actor.spawn_actor` |
| `control_actor.suggest_companions` | `control_actor` | `suggest_companions` | read | read | none | `control_actor.suggest_companions` |
| `control_editor.call_editor_tool` | `control_editor` | `control_editor` | write | write | none | `control_editor.call_editor_tool` |
| `control_editor.call_editor_tool_destructive` | `control_editor` | `control_editor` | destructive | destructive | elevated | `control_editor.call_editor_tool_destructive` |
| `control_editor.close_asset` | `control_editor` | `close_asset` | write | write | none | `control_editor.close_asset` |
| `control_editor.configure_editor` | `control_editor` | `control_editor` | write | write | none | `control_editor.configure_editor` `control_editor.open_editor_tab` `control_editor.close_tab` `control_editor.set_preferences` `control_editor.restore_editor_window` |
| `control_editor.configure_viewport` | `control_editor` | `set_view_mode` | read | read | none | `control_editor.configure_viewport` `control_editor.set_view_mode` `control_editor.set_editor_mode` `control_editor.set_game_view` `control_editor.set_immersive_mode` `control_editor.set_viewport_realtime` `control_editor.show_stats` `control_editor.hide_stats` `control_editor.set_show_flags` |
| `control_editor.console_command` | `control_editor` | `console_command` | write | write | none | `control_editor.console_command` `control_editor.execute_command` |
| `control_editor.create_bookmark` | `control_editor` | `create_bookmark` | write | write | none | `control_editor.create_bookmark` |
| `control_editor.delete_play_test` | `control_editor` | `delete_play_test` | write | write | none | `control_editor.delete_play_test` |
| `control_editor.describe_reflected_api` | `control_editor` | `control_editor` | read | read | none | `control_editor.describe_reflected_api` |
| `control_editor.epic_mcp_status` | `control_editor` | `control_editor` | read | read | none | `control_editor.epic_mcp_status` |
| `control_editor.explore_level` | `control_editor` | `explore_level` | write | write | none | `control_editor.explore_level` |
| `control_editor.focus_actor` | `control_editor` | `focus_actor` | read | read | none | `control_editor.focus_actor` |
| `control_editor.fuzz_blueprint` | `control_editor` | `fuzz_blueprint` | write | write | none | `control_editor.fuzz_blueprint` |
| `control_editor.invoke_reflected_function` | `control_editor` | `control_editor` | destructive | destructive | elevated | `control_editor.invoke_reflected_function` |
| `control_editor.jump_to_bookmark` | `control_editor` | `jump_to_bookmark` | read | read | none | `control_editor.jump_to_bookmark` |
| `control_editor.list_editor_toolsets` | `control_editor` | `control_editor` | read | read | none | `control_editor.list_editor_toolsets` |
| `control_editor.list_play_tests` | `control_editor` | `list_play_tests` | read | read | none | `control_editor.list_play_tests` |
| `control_editor.open_asset` | `control_editor` | `open_asset` | read | read | none | `control_editor.open_asset` |
| `control_editor.open_level` | `control_editor` | `open_level` | write | write | none | `control_editor.open_level` |
| `control_editor.play` | `control_editor` | `play` | write | write | none | `control_editor.play` `control_editor.pause` `control_editor.resume` `control_editor.stop` `control_editor.eject` `control_editor.possess` `control_editor.stop_pie` |
| `control_editor.playtest` | `control_editor` | `playtest` | write | write | none | `control_editor.playtest` |
| `control_editor.read_editor_ui` | `control_editor` | `read_editor_ui` | read | read | none | `control_editor.read_editor_ui` |
| `control_editor.restart_editor` | `control_editor` | `restart_editor` | destructive | destructive | explicit | `control_editor.restart_editor` |
| `control_editor.run_play_tests` | `control_editor` | `run_play_tests` | write | write | none | `control_editor.run_play_tests` |
| `control_editor.save_all` | `control_editor` | `save_all` | write | write | none | `control_editor.save_all` |
| `control_editor.screenshot` | `control_editor` | `screenshot` | read | read | none | `control_editor.screenshot` `control_editor.take_screenshot` |
| `control_editor.set_camera` | `control_editor` | `set_camera` | read | read | none | `control_editor.set_camera` `control_editor.set_camera_fov` `control_editor.set_view_target` `control_editor.set_camera_position` `control_editor.set_viewport_camera` `control_editor.set_game_view_target` |
| `control_editor.set_game_speed` | `control_editor` | `set_game_speed` | write | write | none | `control_editor.set_game_speed` `control_editor.set_fixed_delta_time` `control_editor.step_frame` `control_editor.single_frame_step` |
| `control_editor.set_selected_actors` | `control_editor` | `set_selected_actors` | write | write | none | `control_editor.set_selected_actors` |
| `control_editor.set_viewport_resolution` | `control_editor` | `console_command` | read | read | none | `control_editor.set_viewport_resolution` |
| `control_editor.simulate_input` | `control_editor` | `simulate_input` | write | write | none | `control_editor.simulate_input` |
| `control_editor.start_recording` | `control_editor` | `start_recording` | write | write | none | `control_editor.start_recording` `control_editor.stop_recording` |
| `control_editor.start_video_capture` | `control_editor` | `start_video_capture` | write | write | none | `control_editor.start_video_capture` |
| `control_editor.stop_video_capture` | `control_editor` | `stop_video_capture` | write | write | none | `control_editor.stop_video_capture` |
| `control_editor.undo` | `control_editor` | `undo` | write | write | none | `control_editor.undo` `control_editor.redo` `control_editor.restore_point` |
| `control_editor.video_capture_status` | `control_editor` | `video_capture_status` | read | read | none | `control_editor.video_capture_status` |
| `datatable.create_data_registry` | `manage_asset` | `create_data_registry` | write | write | explicit | `manage_asset.create_data_registry` |
| `datatable.delete_data_table_row` | `manage_asset` | `delete_data_table_row` | destructive | destructive | elevated | `manage_asset.delete_data_table_row` `manage_asset.clear_data_table_rows` |
| `datatable.edit_data_table` | `manage_asset` | `create_data_table` | write | write | explicit | `manage_asset.edit_data_table` `manage_asset.create_data_table` `manage_asset.create_row_struct` `manage_asset.add_data_table_row` `manage_asset.update_data_table_row` `manage_asset.import_data_table_rows` `manage_asset.set_data_table_row_struct` `manage_asset.set_struct_as_row_struct` |
| `datatable.get_data_registry` | `manage_asset` | `get_data_registry` | read | read | none | `manage_asset.get_data_registry` |
| `datatable.inspect_data_table` | `manage_asset` | `get_data_table_row` | read | read | none | `manage_asset.inspect_data_table` `manage_asset.get_data_table_row` `manage_asset.list_data_table_rows` `manage_asset.get_row_struct` |
| `datatable.list_data_registries` | `manage_asset` | `list_data_registries` | read | read | none | `manage_asset.list_data_registries` |
| `enum.delete_enum` | `manage_asset` | `delete_enum` | destructive | destructive | elevated | `manage_asset.delete_enum` `manage_asset.remove_enum_value` |
| `enum.edit_enum` | `manage_asset` | `create_enum` | write | write | explicit | `manage_asset.edit_enum` `manage_asset.create_enum` `manage_asset.add_enum_value` `manage_asset.rename_enum_value` `manage_asset.reorder_enum_values` `manage_asset.set_enum_value_metadata` `manage_asset.split_enum` |
| `enum.get_enum` | `manage_asset` | `get_enum` | read | read | none | `manage_asset.get_enum` |
| `inspect.add_tag` | `inspect` | `control_actor` | write | write | none | `inspect.add_tag` |
| `inspect.analyze_view` | `inspect` | `analyze_view` | read | read | none | `inspect.analyze_view` |
| `inspect.audit_materials` | `inspect` | `audit_materials` | read | read | none | `inspect.audit_materials` |
| `inspect.audit_rendering` | `inspect` | `audit_rendering` | read | read | none | `inspect.audit_rendering` |
| `inspect.audit_store_shots` | `inspect` | `audit_store_shots` | read | read | none | `inspect.audit_store_shots` |
| `inspect.audit_style` | `inspect` | `audit_style` | read | read | none | `inspect.audit_style` |
| `inspect.capture_look` | `inspect` | `capture_look` | write | write | none | `inspect.capture_look` |
| `inspect.capture_passes` | `inspect` | `capture_passes` | read | read | none | `inspect.capture_passes` |
| `inspect.changes_since` | `inspect` | `changes_since` | read | read | none | `inspect.changes_since` |
| `inspect.check_mesh` | `inspect` | `check_mesh` | read | read | none | `inspect.check_mesh` |
| `inspect.compare_images` | `inspect` | `compare_images` | read | read | none | `inspect.compare_images` |
| `inspect.compile_store_shots` | `inspect` | `compile_store_shots` | write | write | none | `inspect.compile_store_shots` |
| `inspect.contact_sheet` | `inspect` | `contact_sheet` | read | read | none | `inspect.contact_sheet` |
| `inspect.create_snapshot` | `inspect` | `control_actor` | write | write | none | `inspect.create_snapshot` `inspect.restore_snapshot` |
| `inspect.delete_look` | `inspect` | `delete_look` | write | write | none | `inspect.delete_look` |
| `inspect.delete_object` | `inspect` | `control_actor` | destructive | destructive | explicit | `inspect.delete_object` |
| `inspect.describe_engine_roles` | `inspect` | `describe_engine_roles` | read | read | none | `inspect.describe_engine_roles` |
| `inspect.describe_view` | `inspect` | `describe_view` | read | read | none | `inspect.describe_view` |
| `inspect.diff_look` | `inspect` | `diff_look` | read | read | none | `inspect.diff_look` |
| `inspect.explain` | `inspect` | `explain_collision` | read | read | none | `inspect.explain` `inspect.explain_collision` `inspect.explain_visible` `inspect.explain_input` `inspect.explain_widget` `inspect.explain_audible` `inspect.explain_lit` |
| `inspect.find_by_class` | `inspect` | `find_by_class` | read | read | none | `inspect.find_by_class` |
| `inspect.get_blueprint_details` | `inspect` | `blueprint_get` | read | read | none | `inspect.get_blueprint_details` |
| `inspect.get_component_details` | `inspect` | `control_actor` | read | read | none | `inspect.get_component_details` `inspect.get_component_property` |
| `inspect.get_components` | `inspect` | `get_components` | read | read | none | `inspect.get_components` |
| `inspect.get_console_variables` | `inspect` | `get_console_variables` | read | read | none | `inspect.get_console_variables` |
| `inspect.get_editor_state` | `inspect` | `get_selected_actors` | read | read | none | `inspect.get_editor_state` `inspect.get_selected_actors` `inspect.get_viewport_info` `inspect.get_world_settings` `inspect.get_project_settings` `inspect.get_editor_settings` `inspect.get_editor_focus` |
| `inspect.get_property` | `inspect` | `get_property` | read | read | none | `inspect.get_property` |
| `inspect.get_stats` | `inspect` | `get_performance_stats` | read | read | none | `inspect.get_stats` `inspect.get_performance_stats` `inspect.get_memory_stats` `inspect.get_scene_stats` `inspect.get_frame_cost` |
| `inspect.inspect_class` | `inspect` | `inspect_class` | read | read | none | `inspect.inspect_class` `inspect.inspect_struct` `inspect.inspect_cdo` |
| `inspect.inspect_object` | `inspect` | `inspect_object` | read | read | none | `inspect.inspect_object` `inspect.get_actor_details` `inspect.get_level_details` `inspect.get_material_details` `inspect.get_mesh_details` `inspect.get_texture_details` |
| `inspect.query_object` | `inspect` | `control_actor` | read | read | none | `inspect.query_object` `inspect.list_objects` `inspect.find_by_tag` `inspect.get_metadata` `inspect.get_bounding_box` `inspect.export` |
| `inspect.query_world` | `inspect` | `query_world` | read | read | none | `inspect.query_world` |
| `inspect.raycast_mesh` | `inspect` | `raycast_mesh` | read | read | none | `inspect.raycast_mesh` |
| `inspect.raycast_world` | `inspect` | `raycast_world` | read | read | none | `inspect.raycast_world` |
| `inspect.read_logpoints` | `inspect` | `read_logpoints` | read | read | none | `inspect.read_logpoints` `inspect.set_logpoints` `inspect.clear_logpoints` |
| `inspect.runtime_report` | `inspect` | `runtime_report` | read | read | none | `inspect.runtime_report` `inspect.pie_report` |
| `inspect.set_component_property` | `inspect` | `control_actor` | write | write | none | `inspect.set_component_property` |
| `inspect.set_property` | `inspect` | `set_property` | write | write | none | `inspect.set_property` |
| `manage_ai.analyze_level_layout` | `manage_ai` | `analyze_level_layout` | read | read | none | `manage_ai.analyze_level_layout` |
| `manage_ai.audit_companion` | `manage_ai` | `audit_companion` | read | read | none | `manage_ai.audit_companion` |
| `manage_ai.audit_squad_tactics` | `manage_ai` | `audit_squad_tactics` | read | read | none | `manage_ai.audit_squad_tactics` |
| `manage_ai.audit_stealth` | `manage_ai` | `audit_stealth` | read | read | none | `manage_ai.audit_stealth` |
| `manage_ai.build_parkour_course` | `manage_ai` | `build_parkour_course` | write | write | none | `manage_ai.build_parkour_course` |
| `manage_ai.compile_companion` | `manage_ai` | `compile_companion` | write | write | none | `manage_ai.compile_companion` |
| `manage_ai.compile_squad_tactics` | `manage_ai` | `compile_squad_tactics` | write | write | none | `manage_ai.compile_squad_tactics` |
| `manage_ai.compile_stealth` | `manage_ai` | `compile_stealth` | write | write | none | `manage_ai.compile_stealth` |
| `manage_ai.configure_navigation` | `manage_ai` | `configure_nav_mesh_settings` | write | write | none | `manage_ai.configure_navigation` `manage_ai.configure_nav_mesh_settings` `manage_ai.set_nav_agent_properties` `manage_ai.configure_nav_area_cost` `manage_ai.set_nav_area_class` `manage_ai.configure_nav_link` `manage_ai.set_nav_link_type` `manage_ai.configure_smart_link_behavior` `manage_ai.rebuild_navigation` |
| `manage_ai.create_ai_controller` | `manage_ai` | `create_ai_controller` | write | write | none | `manage_ai.create_ai_controller` |
| `manage_ai.create_behavior_tree` | `manage_ai` | `create_behavior_tree` | write | write | none | `manage_ai.create_behavior_tree` `manage_ai.create` `manage_ai.create_blackboard` `manage_ai.create_blackboard_asset` |
| `manage_ai.create_nav_actor` | `manage_ai` | `create_nav_link_proxy` | write | write | none | `manage_ai.create_nav_actor` `manage_ai.create_nav_link_proxy` `manage_ai.create_smart_link` `manage_ai.create_nav_modifier` `manage_ai.create_nav_modifier_component` |
| `manage_ai.edit_behavior_tree` | `manage_ai` | `add_composite_node` | write | write | none | `manage_ai.edit_behavior_tree` `manage_ai.add_composite_node` `manage_ai.add_task_node` `manage_ai.add_decorator` `manage_ai.add_service` `manage_ai.add_node` `manage_ai.add_subnode` `manage_ai.connect_nodes` `manage_ai.break_connections` `manage_ai.configure_bt_node` `manage_ai.set_node_properties` `manage_ai.remove_node` |
| `manage_ai.edit_blackboard` | `manage_ai` | `add_blackboard_key` | write | write | none | `manage_ai.edit_blackboard` `manage_ai.add_blackboard_key` `manage_ai.set_blackboard_value` `manage_ai.set_key_instance_synced` |
| `manage_ai.edit_eqs_query` | `manage_ai` | `create_eqs_query` | write | write | none | `manage_ai.edit_eqs_query` `manage_ai.create_eqs_query` `manage_ai.add_eqs_generator` `manage_ai.add_eqs_test` `manage_ai.add_eqs_context` `manage_ai.configure_test_scoring` |
| `manage_ai.edit_mass_entity` | `manage_ai` | `create_mass_entity_config` | write | write | none | `manage_ai.edit_mass_entity` `manage_ai.create_mass_entity_config` `manage_ai.configure_mass_entity` `manage_ai.add_mass_spawner` |
| `manage_ai.edit_smart_object` | `manage_ai` | `create_smart_object_definition` | write | write | none | `manage_ai.edit_smart_object` `manage_ai.create_smart_object_definition` `manage_ai.add_smart_object_slot` `manage_ai.configure_slot_behavior` `manage_ai.add_smart_object_component` |
| `manage_ai.edit_state_tree` | `manage_ai` | `create_state_tree` | write | write | none | `manage_ai.edit_state_tree` `manage_ai.create_state_tree` `manage_ai.add_state_tree_state` `manage_ai.add_state_tree_transition` `manage_ai.configure_state_tree_task` `manage_ai.add_state_tree_node` |
| `manage_ai.generate_flow_field` | `manage_ai` | `generate_flow_field` | write | write | none | `manage_ai.generate_flow_field` |
| `manage_ai.get_ai_info` | `manage_ai` | `get_ai_info` | read | read | none | `manage_ai.get_ai_info` `manage_ai.get_navigation_info` `manage_ai.get_navigation_path` |
| `manage_ai.get_live_ai_state` | `manage_ai` | `get_live_ai_state` | read | read | none | `manage_ai.get_live_ai_state` |
| `manage_ai.get_tree` | `manage_ai` | `get_tree` | read | read | none | `manage_ai.get_tree` `manage_ai.get_blackboard_value` |
| `manage_ai.measure_racing_car` | `manage_ai` | `measure_racing_car` | write | write | none | `manage_ai.measure_racing_car` |
| `manage_ai.place_smart_objects` | `manage_ai` | `place_smart_objects` | write | write | none | `manage_ai.place_smart_objects` |
| `manage_ai.plan_crowd_schedule` | `manage_ai` | `plan_crowd_schedule` | write | write | none | `manage_ai.plan_crowd_schedule` |
| `manage_ai.plan_racing_line` | `manage_ai` | `plan_racing_line` | write | write | none | `manage_ai.plan_racing_line` |
| `manage_ai.prove_reachable` | `manage_ai` | `prove_reachable` | read | read | none | `manage_ai.prove_reachable` |
| `manage_ai.run_behavior_tree` | `manage_ai` | `run_behavior_tree` | write | write | none | `manage_ai.run_behavior_tree` `manage_ai.stop_behavior_tree` `manage_ai.assign_behavior_tree` `manage_ai.assign_blackboard` |
| `manage_ai.run_bot_playtest` | `manage_ai` | `run_bot_playtest` | write | write | none | `manage_ai.run_bot_playtest` |
| `manage_ai.set_ai_movement` | `manage_ai` | `set_ai_movement` | write | write | none | `manage_ai.set_ai_movement` |
| `manage_ai.set_focus` | `manage_ai` | `set_focus` | write | write | none | `manage_ai.set_focus` `manage_ai.clear_focus` |
| `manage_ai.setup_perception` | `manage_ai` | `setup_perception` | write | write | none | `manage_ai.setup_perception` `manage_ai.add_ai_perception_component` `manage_ai.configure_sight_config` `manage_ai.configure_hearing_config` `manage_ai.configure_damage_sense_config` `manage_ai.set_perception_team` `manage_ai.set_ai_perception` |
| `manage_ai.verify_crowd_schedule` | `manage_ai` | `verify_crowd_schedule` | read | read | none | `manage_ai.verify_crowd_schedule` |
| `manage_ai.verify_flow_field` | `manage_ai` | `verify_flow_field` | read | read | none | `manage_ai.verify_flow_field` |
| `manage_ai.verify_lock_and_key` | `manage_ai` | `verify_lock_and_key` | read | read | none | `manage_ai.verify_lock_and_key` |
| `manage_ai.verify_nne_model` | `manage_ai` | `verify_nne_model` | read | read | none | `manage_ai.verify_nne_model` |
| `manage_ai.verify_quests` | `manage_ai` | `verify_quests` | read | read | none | `manage_ai.verify_quests` |
| `manage_ai.verify_racing_line` | `manage_ai` | `verify_racing_line` | read | read | none | `manage_ai.verify_racing_line` |
| `manage_ai.verify_smart_objects` | `manage_ai` | `verify_smart_objects` | read | read | none | `manage_ai.verify_smart_objects` |
| `manage_ai.verify_state_tree` | `manage_ai` | `verify_state_tree` | read | read | none | `manage_ai.verify_state_tree` |
| `manage_ai.verify_traversal` | `manage_ai` | `verify_traversal` | read | read | none | `manage_ai.verify_traversal` |
| `manage_audio.analyze_acoustics` | `manage_audio` | `manage_audio` | read | read | none | `manage_audio.analyze_acoustics` |
| `manage_audio.analyze_music` | `manage_audio` | `manage_audio` | read | read | none | `manage_audio.analyze_music` |
| `manage_audio.audit_acoustics` | `manage_audio` | `manage_audio` | read | read | none | `manage_audio.audit_acoustics` |
| `manage_audio.audit_adaptive_music` | `manage_audio` | `manage_audio` | read | read | none | `manage_audio.audit_adaptive_music` |
| `manage_audio.audit_impact_sound` | `manage_audio` | `manage_audio` | read | read | none | `manage_audio.audit_impact_sound` |
| `manage_audio.audit_impulse_response` | `manage_audio` | `manage_audio` | read | read | none | `manage_audio.audit_impulse_response` |
| `manage_audio.audit_soundscape` | `manage_audio` | `manage_audio` | read | read | none | `manage_audio.audit_soundscape` |
| `manage_audio.audit_sweeteners` | `manage_audio` | `manage_audio` | read | read | none | `manage_audio.audit_sweeteners` |
| `manage_audio.bake_impulse_response` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.bake_impulse_response` |
| `manage_audio.compile_acoustics` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.compile_acoustics` |
| `manage_audio.compile_adaptive_music` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.compile_adaptive_music` |
| `manage_audio.compile_impact_sound` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.compile_impact_sound` |
| `manage_audio.compile_soundscape` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.compile_soundscape` |
| `manage_audio.compile_sweeteners` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.compile_sweeteners` |
| `manage_audio.configure_sound_attenuation` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.configure_sound_attenuation` `manage_audio.configure_distance_attenuation` `manage_audio.configure_spatialization` `manage_audio.configure_occlusion` `manage_audio.configure_reverb_send` `manage_audio.set_audio_occlusion` `manage_audio.set_sound_attenuation` |
| `manage_audio.configure_sound_class` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.configure_sound_class` `manage_audio.set_class_parent` `manage_audio.set_class_properties` `manage_audio.add_mix_modifier` `manage_audio.configure_mix_eq` |
| `manage_audio.control_sound_mix` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.control_sound_mix` `manage_audio.push_sound_mix` `manage_audio.pop_sound_mix` `manage_audio.set_base_sound_mix` `manage_audio.set_sound_mix_class_override` `manage_audio.clear_sound_mix_class_override` |
| `manage_audio.create_audio_actor` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.create_audio_actor` `manage_audio.create_ambient_sound` `manage_audio.create_audio_component` `manage_audio.create_reverb_zone` |
| `manage_audio.create_audio_asset` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.create_audio_asset` `manage_audio.create_sound_cue` `manage_audio.create_sound_class` `manage_audio.create_sound_mix` `manage_audio.create_attenuation_settings` `manage_audio.create_sound_concurrency` `manage_audio.create_reverb_effect` `manage_audio.create_dialogue_voice` `manage_audio.create_dialogue_wave` `manage_audio.create_source_effect_chain` `manage_audio.create_submix_effect` |
| `manage_audio.edit_metasound` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.edit_metasound` `manage_audio.create_metasound` `manage_audio.add_metasound_input` `manage_audio.add_metasound_output` `manage_audio.add_metasound_node` `manage_audio.connect_metasound_nodes` `manage_audio.disconnect_metasound_nodes` `manage_audio.remove_metasound_node` `manage_audio.set_metasound_default` `manage_audio.build_metasound` |
| `manage_audio.edit_sound_cue` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.edit_sound_cue` `manage_audio.add_cue_node` `manage_audio.connect_cue_nodes` `manage_audio.set_cue_attenuation` `manage_audio.set_cue_concurrency` `manage_audio.set_doppler_effect` `manage_audio.add_source_effect` |
| `manage_audio.fade_sound` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.fade_sound` `manage_audio.fade_sound_in` `manage_audio.fade_sound_out` |
| `manage_audio.get_audio_info` | `manage_audio` | `manage_audio` | read | read | none | `manage_audio.get_audio_info` |
| `manage_audio.get_metasound_graph` | `manage_audio` | `manage_audio` | read | read | none | `manage_audio.get_metasound_graph` |
| `manage_audio.list_metasound_nodes` | `manage_audio` | `manage_audio` | read | read | none | `manage_audio.list_metasound_nodes` |
| `manage_audio.measure_loudness` | `manage_audio` | `manage_audio` | read | read | none | `manage_audio.measure_loudness` |
| `manage_audio.normalize_loudness` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.normalize_loudness` |
| `manage_audio.play_adaptive_music` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.play_adaptive_music` |
| `manage_audio.play_sound` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.play_sound` `manage_audio.play_sound_2d` `manage_audio.play_sound_at_location` `manage_audio.spawn_sound_at_location` `manage_audio.play_sound_attached` `manage_audio.prime_sound` `manage_audio.play_sound_measure` |
| `manage_audio.play_sweeteners` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.play_sweeteners` |
| `manage_audio.set_dialogue_context` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.set_dialogue_context` |
| `manage_audio.set_music_state` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.set_music_state` |
| `manage_audio.set_sound_looping` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.set_sound_looping` |
| `manage_audio.set_sound_volume` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.set_sound_volume` |
| `manage_audio.set_subtitles` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.set_subtitles` |
| `manage_audio.stop_sound` | `manage_audio` | `manage_audio` | write | write | none | `manage_audio.stop_sound` `manage_audio.pause_sound` `manage_audio.resume_sound` |
| `manage_character.audit_camera_envelope` | `manage_character` | `audit_camera_envelope` | read | read | none | `manage_character.audit_camera_envelope` |
| `manage_character.audit_metahuman` | `manage_character` | `audit_metahuman` | read | read | none | `manage_character.audit_metahuman` |
| `manage_character.build_metahuman` | `manage_character` | `build_metahuman` | write | write | none | `manage_character.build_metahuman` |
| `manage_character.compile_camera_envelope` | `manage_character` | `compile_camera_envelope` | write | write | none | `manage_character.compile_camera_envelope` |
| `manage_character.configure_character` | `manage_character` | `configure_movement_speeds` | write | write | none | `manage_character.configure_character` `manage_character.configure_movement_speeds` `manage_character.configure_jump` `manage_character.configure_crouch` `manage_character.configure_rotation` `manage_character.configure_capsule_component` `manage_character.configure_mesh_component` `manage_character.configure_camera_component` `manage_character.configure_nav_movement` |
| `manage_character.create_character_blueprint` | `manage_character` | `create_character_blueprint` | write | write | none | `manage_character.create_character_blueprint` |
| `manage_character.create_metahuman` | `manage_character` | `create_metahuman` | write | write | none | `manage_character.create_metahuman` |
| `manage_character.export_metahuman` | `manage_character` | `export_metahuman` | write | write | none | `manage_character.export_metahuman` |
| `manage_character.get_character_info` | `manage_character` | `get_character_info` | read | read | none | `manage_character.get_character_info` |
| `manage_character.metahuman_status` | `manage_character` | `metahuman_status` | read | read | none | `manage_character.metahuman_status` |
| `manage_character.rig_metahuman` | `manage_character` | `rig_metahuman` | write | write | none | `manage_character.rig_metahuman` |
| `manage_character.set_movement_property` | `manage_character` | `set_walk_speed` | write | write | none | `manage_character.set_movement_property` `manage_character.set_walk_speed` `manage_character.set_jump_height` `manage_character.set_gravity_scale` `manage_character.set_ground_friction` `manage_character.set_braking_deceleration` |
| `manage_character.setup_movement` | `manage_character` | `setup_movement` | write | write | none | `manage_character.setup_movement` |
| `manage_character.tune_gameplay_camera` | `manage_character` | `tune_gameplay_camera` | write | write | none | `manage_character.tune_gameplay_camera` |
| `manage_character.verify_gameplay_camera` | `manage_character` | `verify_gameplay_camera` | write | write | none | `manage_character.verify_gameplay_camera` |
| `manage_combat.apply_damage` | `manage_combat` | `apply_damage` | write | write | none | `manage_combat.apply_damage` |
| `manage_combat.audit_boss_encounter` | `manage_combat` | `audit_boss_encounter` | read | read | none | `manage_combat.audit_boss_encounter` |
| `manage_combat.audit_combat_feel` | `manage_combat` | `audit_combat_feel` | read | read | none | `manage_combat.audit_combat_feel` |
| `manage_combat.audit_weapon_handling` | `manage_combat` | `audit_weapon_handling` | read | read | none | `manage_combat.audit_weapon_handling` |
| `manage_combat.compile_boss_encounter` | `manage_combat` | `compile_boss_encounter` | write | write | none | `manage_combat.compile_boss_encounter` |
| `manage_combat.compile_combat_feel` | `manage_combat` | `compile_combat_feel` | write | write | none | `manage_combat.compile_combat_feel` |
| `manage_combat.compile_weapon_handling` | `manage_combat` | `compile_weapon_handling` | write | write | none | `manage_combat.compile_weapon_handling` |
| `manage_combat.configure_damage` | `manage_combat` | `configure_hit_detection` | write | write | none | `manage_combat.configure_damage` `manage_combat.configure_hit_detection` `manage_combat.setup_hitbox_component` |
| `manage_combat.configure_projectile` | `manage_combat` | `configure_projectile` | write | write | none | `manage_combat.configure_projectile` `manage_combat.configure_projectile_movement` `manage_combat.configure_projectile_collision` `manage_combat.configure_projectile_homing` |
| `manage_combat.configure_weapon` | `manage_combat` | `configure_weapon_mesh` | write | write | none | `manage_combat.configure_weapon` `manage_combat.configure_weapon_mesh` `manage_combat.setup_attachment_system` |
| `manage_combat.create_combat_asset` | `manage_combat` | `create_weapon_blueprint` | write | write | none | `manage_combat.create_combat_asset` `manage_combat.create_weapon_blueprint` `manage_combat.create_projectile_blueprint` `manage_combat.create_damage_type` `manage_combat.setup_damage_type` |
| `manage_combat.get_combat_info` | `manage_combat` | `get_combat_info` | read | read | none | `manage_combat.get_combat_info` `manage_combat.get_combat_stats` |
| `manage_effect.activate` | `manage_effect` | `activate` | write | write | none | `manage_effect.activate` `manage_effect.deactivate` `manage_effect.reset` `manage_effect.activate_effect` |
| `manage_effect.add_niagara_data_interface` | `manage_effect` | `add_static_mesh_data_interface` | write | write | none | `manage_effect.add_niagara_data_interface` `manage_effect.add_static_mesh_data_interface` `manage_effect.add_skeletal_mesh_data_interface` `manage_effect.add_spline_data_interface` `manage_effect.add_collision_query_data_interface` `manage_effect.add_audio_spectrum_data_interface` |
| `manage_effect.add_niagara_module` | `manage_effect` | `add_niagara_module` | write | write | none | `manage_effect.add_niagara_module` `manage_effect.add_spawn_rate_module` `manage_effect.add_spawn_burst_module` `manage_effect.add_spawn_per_unit_module` `manage_effect.add_initialize_particle_module` `manage_effect.add_velocity_module` `manage_effect.add_acceleration_module` `manage_effect.add_force_module` `manage_effect.add_color_module` `manage_effect.add_size_module` `manage_effect.add_collision_module` `manage_effect.add_kill_particles_module` `manage_effect.add_camera_offset_module` `manage_effect.add_particle_state_module` `manage_effect.add_sprite_renderer_module` `manage_effect.add_mesh_renderer_module` `manage_effect.add_ribbon_renderer_module` `manage_effect.add_light_renderer_module` `manage_effect.add_simulation_stage` `manage_effect.add_event_generator` `manage_effect.add_event_receiver` |
| `manage_effect.advance_simulation` | `manage_effect` | `advance_simulation` | write | write | none | `manage_effect.advance_simulation` |
| `manage_effect.audit_juice` | `manage_effect` | `audit_juice` | read | read | none | `manage_effect.audit_juice` |
| `manage_effect.audit_niagara` | `manage_effect` | `audit_niagara` | read | read | none | `manage_effect.audit_niagara` |
| `manage_effect.cleanup` | `manage_effect` | `cleanup` | destructive | destructive | explicit | `manage_effect.cleanup` |
| `manage_effect.compile_juice` | `manage_effect` | `compile_juice` | write | write | none | `manage_effect.compile_juice` |
| `manage_effect.create_dynamic_light` | `manage_effect` | `create_dynamic_light` | write | write | none | `manage_effect.create_dynamic_light` |
| `manage_effect.create_effect` | `manage_effect` | `create_niagara_system` | write | write | none | `manage_effect.create_effect` `manage_effect.create_niagara_system` `manage_effect.create_niagara_emitter` `manage_effect.create_niagara_effect_type` `manage_effect.create_niagara_ribbon` `manage_effect.create_particle_trail` `manage_effect.create_impact_effect` `manage_effect.create_environment_effect` `manage_effect.create_volumetric_fog` `manage_effect.niagara` `manage_effect.particle` |
| `manage_effect.create_niagara_hlsl_module` | `manage_effect` | `create_niagara_hlsl_module` | write | write | none | `manage_effect.create_niagara_hlsl_module` |
| `manage_effect.debug_shape` | `manage_effect` | `debug_shape` | write | write | none | `manage_effect.debug_shape` `manage_effect.clear_debug_shapes` |
| `manage_effect.edit_niagara_system` | `manage_effect` | `add_emitter_to_system` | write | write | none | `manage_effect.edit_niagara_system` `manage_effect.add_emitter_to_system` `manage_effect.add_user_parameter` `manage_effect.bind_parameter_to_source` `manage_effect.set_parameter_value` `manage_effect.set_niagara_parameter` `manage_effect.set_niagara_dynamic_input` `manage_effect.set_emitter_properties` `manage_effect.enable_gpu_simulation` `manage_effect.connect_niagara_pins` `manage_effect.set_niagara_system_properties` `manage_effect.set_emitter_simulation` |
| `manage_effect.get_niagara_info` | `manage_effect` | `get_niagara_info` | read | read | none | `manage_effect.get_niagara_info` `manage_effect.validate_niagara_system` |
| `manage_effect.list_debug_shapes` | `manage_effect` | `list_debug_shapes` | read | read | none | `manage_effect.list_debug_shapes` |
| `manage_effect.make_sparse_volume` | `manage_effect` | `make_sparse_volume` | write | write | none | `manage_effect.make_sparse_volume` |
| `manage_effect.make_vertex_animation` | `manage_effect` | `make_vertex_animation` | write | write | none | `manage_effect.make_vertex_animation` |
| `manage_effect.measure_juice` | `manage_effect` | `measure_juice` | write | write | none | `manage_effect.measure_juice` |
| `manage_effect.remove_niagara_node` | `manage_effect` | `remove_niagara_node` | destructive | destructive | explicit | `manage_effect.remove_niagara_node` |
| `manage_effect.spawn_niagara` | `manage_effect` | `spawn_niagara` | write | write | none | `manage_effect.spawn_niagara` |
| `manage_effect.verify_sparse_volume` | `manage_effect` | `verify_sparse_volume` | read | read | none | `manage_effect.verify_sparse_volume` |
| `manage_effect.verify_vertex_animation` | `manage_effect` | `verify_vertex_animation` | read | read | none | `manage_effect.verify_vertex_animation` |
| `manage_gas.audit_gas` | `manage_gas` | `audit_gas` | read | read | none | `manage_gas.audit_gas` |
| `manage_gas.configure_ability` | `manage_gas` | `set_ability_tags` | write | write | none | `manage_gas.configure_ability` `manage_gas.set_ability_tags` `manage_gas.set_ability_cooldown` `manage_gas.set_ability_costs` `manage_gas.set_activation_policy` `manage_gas.set_instancing_policy` `manage_gas.add_ability` |
| `manage_gas.configure_asc` | `manage_gas` | `configure_asc` | write | write | none | `manage_gas.configure_asc` `manage_gas.add_ability_system_component` `manage_gas.add_asc_attribute_set` |
| `manage_gas.configure_attribute_set` | `manage_gas` | `add_attribute` | write | write | none | `manage_gas.configure_attribute_set` `manage_gas.add_attribute` `manage_gas.set_attribute_base_value` |
| `manage_gas.configure_gameplay_effect` | `manage_gas` | `set_effect_duration` | write | write | none | `manage_gas.configure_gameplay_effect` `manage_gas.set_effect_duration` `manage_gas.set_effect_stacking` `manage_gas.set_effect_tags` `manage_gas.add_effect_modifier` `manage_gas.set_modifier_magnitude` `manage_gas.add_effect_execution_calculation` `manage_gas.add_effect_cue` |
| `manage_gas.create_gas_asset` | `manage_gas` | `create_gameplay_ability` | write | write | none | `manage_gas.create_gas_asset` `manage_gas.create_gameplay_ability` `manage_gas.create_gameplay_effect` `manage_gas.create_attribute_set` `manage_gas.create_gameplay_cue_notify` `manage_gas.create_execution_calculation` |
| `manage_gas.get_gas_info` | `manage_gas` | `get_gas_info` | read | read | none | `manage_gas.get_gas_info` |
| `manage_gas.get_live_gas_state` | `manage_gas` | `get_live_gas_state` | read | read | none | `manage_gas.get_live_gas_state` |
| `manage_gas.register_gameplay_tags` | `manage_gas` | `register_gameplay_tags` | write | write | none | `manage_gas.register_gameplay_tags` |
| `manage_geometry.array_mesh` | `manage_geometry` | `array_linear` | write | write | none | `manage_geometry.array_mesh` `manage_geometry.array_linear` `manage_geometry.array_radial` |
| `manage_geometry.audit_hard_surface` | `manage_geometry` | `audit_hard_surface` | read | read | none | `manage_geometry.audit_hard_surface` |
| `manage_geometry.bake_mesh_maps` | `manage_geometry` | `bake_mesh_maps` | write | write | none | `manage_geometry.bake_mesh_maps` |
| `manage_geometry.boolean_mesh` | `manage_geometry` | `boolean_union` | write | write | none | `manage_geometry.boolean_mesh` `manage_geometry.boolean_union` `manage_geometry.boolean_subtract` `manage_geometry.boolean_intersection` `manage_geometry.boolean_trim` `manage_geometry.self_union` `manage_geometry.mesh_boolean` |
| `manage_geometry.check_manifold` | `manage_geometry` | `check_manifold` | read | read | none | `manage_geometry.check_manifold` |
| `manage_geometry.compile_hard_surface` | `manage_geometry` | `compile_hard_surface` | write | write | none | `manage_geometry.compile_hard_surface` |
| `manage_geometry.compile_sculpt` | `manage_geometry` | `compile_sculpt` | write | write | none | `manage_geometry.compile_sculpt` |
| `manage_geometry.compile_texture_graph` | `manage_geometry` | `compile_texture_graph` | write | write | none | `manage_geometry.compile_texture_graph` |
| `manage_geometry.configure_mesh_collision` | `manage_geometry` | `generate_collision` | write | write | none | `manage_geometry.configure_mesh_collision` `manage_geometry.generate_collision` `manage_geometry.generate_complex_collision` `manage_geometry.simplify_collision` |
| `manage_geometry.configure_mesh_lods` | `manage_geometry` | `generate_lods` | write | write | none | `manage_geometry.configure_mesh_lods` `manage_geometry.generate_lods` `manage_geometry.set_lod_settings` `manage_geometry.set_lod_screen_sizes` |
| `manage_geometry.convert_to_nanite` | `manage_geometry` | `convert_to_nanite` | write | write | none | `manage_geometry.convert_to_nanite` |
| `manage_geometry.convert_to_static_mesh` | `manage_geometry` | `convert_to_static_mesh` | write | write | none | `manage_geometry.convert_to_static_mesh` |
| `manage_geometry.create_primitive` | `manage_geometry` | `create_box` | write | write | none | `manage_geometry.create_primitive` `manage_geometry.create_box` `manage_geometry.create_sphere` `manage_geometry.create_cylinder` `manage_geometry.create_cone` `manage_geometry.create_capsule` `manage_geometry.create_plane` `manage_geometry.create_disc` `manage_geometry.create_ring` `manage_geometry.create_torus` `manage_geometry.create_pipe` `manage_geometry.create_arch` `manage_geometry.create_ramp` `manage_geometry.create_stairs` `manage_geometry.create_spiral_stairs` `manage_geometry.create_roof` `manage_geometry.create_sdf` |
| `manage_geometry.deform_mesh` | `manage_geometry` | `bend` | write | write | none | `manage_geometry.deform_mesh` `manage_geometry.bend` `manage_geometry.twist` `manage_geometry.taper` `manage_geometry.stretch` `manage_geometry.spherify` `manage_geometry.cylindrify` `manage_geometry.smooth` `manage_geometry.relax` `manage_geometry.noise_deform` `manage_geometry.lattice_deform` `manage_geometry.displace_by_texture` |
| `manage_geometry.edit_dynamic_mesh` | `manage_geometry` | `create_procedural_mesh` | write | write | none | `manage_geometry.edit_dynamic_mesh` `manage_geometry.create_procedural_mesh` `manage_geometry.append_vertex` `manage_geometry.append_triangle` `manage_geometry.append_polygons` `manage_geometry.append_cuboids` `manage_geometry.append_loft` `manage_geometry.append_tubes` `manage_geometry.append_mesh` `manage_geometry.delete_triangles` `manage_geometry.set_vertex_position` `manage_geometry.set_vertex_color` `manage_geometry.bake_vertex_colors` `manage_geometry.set_material_id` `manage_geometry.set_uvs` `manage_geometry.split_normals` `manage_geometry.translate_mesh` `manage_geometry.difference` |
| `manage_geometry.edit_uvs` | `manage_geometry` | `auto_uv` | write | write | none | `manage_geometry.edit_uvs` `manage_geometry.auto_uv` `manage_geometry.unwrap_uv` `manage_geometry.project_uv` `manage_geometry.pack_uv_islands` `manage_geometry.transform_uvs` |
| `manage_geometry.get_mesh_info` | `manage_geometry` | `get_mesh_info` | read | read | none | `manage_geometry.get_mesh_info` |
| `manage_geometry.get_vertex_position` | `manage_geometry` | `get_vertex_position` | read | read | none | `manage_geometry.get_vertex_position` |
| `manage_geometry.mirror` | `manage_geometry` | `mirror` | write | write | none | `manage_geometry.mirror` |
| `manage_geometry.model_mesh` | `manage_geometry` | `extrude` | write | write | none | `manage_geometry.model_mesh` `manage_geometry.extrude` `manage_geometry.inset` `manage_geometry.outset` `manage_geometry.offset_faces` `manage_geometry.bevel` `manage_geometry.chamfer` `manage_geometry.bridge` `manage_geometry.loft` `manage_geometry.sweep` `manage_geometry.revolve` `manage_geometry.shell` `manage_geometry.loop_cut` `manage_geometry.edge_split` `manage_geometry.poke` `manage_geometry.quadrangulate` `manage_geometry.extrude_along_spline` `manage_geometry.duplicate_along_spline` |
| `manage_geometry.optimize_mesh` | `manage_geometry` | `simplify_mesh` | write | write | none | `manage_geometry.optimize_mesh` `manage_geometry.simplify_mesh` `manage_geometry.remesh_uniform` `manage_geometry.remesh_voxel` `manage_geometry.subdivide` `manage_geometry.morphology` `manage_geometry.merge_vertices` `manage_geometry.weld_vertices` `manage_geometry.remove_degenerates` `manage_geometry.fill_holes` `manage_geometry.flip_normals` `manage_geometry.recalculate_normals` `manage_geometry.recompute_tangents` |
| `manage_geometry.repair_manifold` | `manage_geometry` | `repair_manifold` | write | write | none | `manage_geometry.repair_manifold` |
| `manage_geometry.split_mesh` | `manage_geometry` | `split_mesh` | write | write | none | `manage_geometry.split_mesh` |
| `manage_geometry.winding_number` | `manage_geometry` | `winding_number` | read | read | none | `manage_geometry.winding_number` |
| `manage_interaction.configure_interactable` | `manage_interaction` | `configure_door_properties` | write | write | none | `manage_interaction.configure_interactable` `manage_interaction.configure_door_properties` `manage_interaction.configure_chest_properties` `manage_interaction.configure_switch_properties` `manage_interaction.configure_interaction_trace` |
| `manage_interaction.create_interactable` | `manage_interaction` | `create_door_actor` | write | write | none | `manage_interaction.create_interactable` `manage_interaction.create_door_actor` `manage_interaction.create_chest_actor` `manage_interaction.create_switch_actor` `manage_interaction.create_lever_actor` `manage_interaction.create_trigger_actor` `manage_interaction.create_interactable_interface` `manage_interaction.create_interaction_component` |
| `manage_interaction.get_interaction_info` | `manage_interaction` | `get_interaction_info` | read | read | none | `manage_interaction.get_interaction_info` |
| `manage_interaction.verify_dialogue` | `manage_interaction` | `verify_dialogue` | read | read | none | `manage_interaction.verify_dialogue` |
| `manage_inventory.audit_economy` | `manage_inventory` | `audit_economy` | read | read | none | `manage_inventory.audit_economy` |
| `manage_inventory.configure_crafting` | `manage_inventory` | `add_recipe_ingredient` | write | write | none | `manage_inventory.configure_crafting` `manage_inventory.add_recipe_ingredient` `manage_inventory.configure_recipe_requirements` |
| `manage_inventory.configure_item` | `manage_inventory` | `set_item_properties` | write | write | none | `manage_inventory.configure_item` `manage_inventory.set_item_properties` `manage_inventory.set_item_icon` `manage_inventory.configure_item_stacking` `manage_inventory.assign_item_category` |
| `manage_inventory.configure_loot` | `manage_inventory` | `add_loot_entry` | write | write | none | `manage_inventory.configure_loot` `manage_inventory.add_loot_entry` `manage_inventory.remove_loot_entry` `manage_inventory.set_loot_quality_tiers` |
| `manage_inventory.create_inventory_asset` | `manage_inventory` | `create_item_data_asset` | write | write | none | `manage_inventory.create_inventory_asset` `manage_inventory.create_item_data_asset` `manage_inventory.create_item_category` `manage_inventory.create_loot_table` `manage_inventory.create_crafting_recipe` `manage_inventory.create_crafting_station` |
| `manage_inventory.get_inventory_info` | `manage_inventory` | `get_inventory_info` | read | read | none | `manage_inventory.get_inventory_info` |
| `manage_inventory.set_inventory_replication` | `manage_inventory` | `set_inventory_replication` | write | write | none | `manage_inventory.set_inventory_replication` |
| `manage_level.add_sublevel` | `manage_level` | `add_sublevel` | write | write | none | `manage_level.add_sublevel` |
| `manage_level.create_level` | `manage_level` | `manage_level_structure` | write | write | none | `manage_level.create_level` |
| `manage_level.create_light` | `manage_level` | `manage_lighting` | write | write | none | `manage_level.create_light` |
| `manage_level.delete` | `manage_level` | `delete_level` | destructive | destructive | explicit | `manage_level.delete` `manage_level.delete_level` |
| `manage_level.duplicate_level` | `manage_level` | `duplicate` | write | write | none | `manage_level.duplicate_level` `manage_level.rename_level` |
| `manage_level.export_level` | `manage_level` | `export_level` | write | write | none | `manage_level.export_level` |
| `manage_level.get_summary` | `manage_level` | `get_summary` | read | read | none | `manage_level.get_summary` `manage_level.get_current_level` |
| `manage_level.import_level` | `manage_level` | `import_level` | write | write | none | `manage_level.import_level` |
| `manage_level.list_levels` | `manage_level` | `list_levels` | read | read | none | `manage_level.list_levels` |
| `manage_level.load` | `manage_level` | `load` | write | write | none | `manage_level.load` `manage_level.load_level` |
| `manage_level.move_actors_to_level` | `manage_level` | `move_actors_to_level` | destructive | destructive | explicit | `manage_level.move_actors_to_level` |
| `manage_level.remove_sublevel` | `manage_level` | `remove_sublevel` | destructive | destructive | explicit | `manage_level.remove_sublevel` |
| `manage_level.run_map_check` | `manage_level` | `run_map_check` | read | read | none | `manage_level.run_map_check` |
| `manage_level.save` | `manage_level` | `save` | write | write | none | `manage_level.save` `manage_level.save_as` `manage_level.save_level` `manage_level.save_level_as` |
| `manage_level.set_current_level` | `manage_level` | `set_current_level` | write | write | none | `manage_level.set_current_level` |
| `manage_level.set_metadata` | `manage_level` | `set_metadata` | write | write | none | `manage_level.set_metadata` |
| `manage_level.set_world_settings` | `manage_level` | `set_level_world_settings` | write | write | none | `manage_level.set_world_settings` |
| `manage_level.stream` | `manage_level` | `stream_level` | write | write | none | `manage_level.stream` `manage_level.unload` |
| `manage_level.unload_level` | `manage_level` | `unload_level` | write | write | none | `manage_level.unload_level` |
| `manage_level.validate_level` | `manage_level` | `validate_level` | read | read | none | `manage_level.validate_level` |
| `manage_level_structure.audit_arena` | `manage_level_structure` | `audit_arena` | read | read | none | `manage_level_structure.audit_arena` |
| `manage_level_structure.audit_world_partition` | `manage_level_structure` | `audit_world_partition` | read | read | none | `manage_level_structure.audit_world_partition` |
| `manage_level_structure.build_hlods` | `manage_level_structure` | `build_hlods` | write | write | none | `manage_level_structure.build_hlods` |
| `manage_level_structure.configure_level_streaming` | `manage_level_structure` | `configure_level_streaming` | write | write | none | `manage_level_structure.configure_level_streaming` `manage_level_structure.set_streaming_distance` `manage_level_structure.enable_world_partition` `manage_level_structure.configure_grid_size` `manage_level_structure.configure_hlod_layer` `manage_level_structure.assign_actor_to_data_layer` |
| `manage_level_structure.create_level_structure` | `manage_level_structure` | `create_level` | write | write | none | `manage_level_structure.create_level_structure` `manage_level_structure.create_level` `manage_level_structure.create_sublevel` `manage_level_structure.create_level_instance` `manage_level_structure.create_packed_level_actor` `manage_level_structure.create_data_layer` `manage_level_structure.create_minimap_volume` |
| `manage_level_structure.create_volume` | `manage_level_structure` | `create_volume` | write | write | none | `manage_level_structure.create_volume` `manage_level_structure.create_trigger_volume` `manage_level_structure.add_trigger_volume` `manage_level_structure.create_trigger_box` `manage_level_structure.create_trigger_sphere` `manage_level_structure.create_trigger_capsule` `manage_level_structure.create_blocking_volume` `manage_level_structure.add_blocking_volume` `manage_level_structure.create_kill_z_volume` `manage_level_structure.add_kill_z_volume` `manage_level_structure.create_pain_causing_volume` `manage_level_structure.create_physics_volume` `manage_level_structure.add_physics_volume` `manage_level_structure.create_audio_volume` `manage_level_structure.create_reverb_volume` `manage_level_structure.create_cull_distance_volume` `manage_level_structure.add_cull_distance_volume` `manage_level_structure.create_precomputed_visibility_volume` `manage_level_structure.create_lightmass_importance_volume` `manage_level_structure.create_nav_mesh_bounds_volume` `manage_level_structure.create_nav_modifier_volume` `manage_level_structure.create_camera_blocking_volume` `manage_level_structure.create_post_process_volume` `manage_level_structure.add_post_process_volume` |
| `manage_level_structure.edit_level_blueprint` | `manage_level_structure` | `open_level_blueprint` | write | write | none | `manage_level_structure.edit_level_blueprint` `manage_level_structure.open_level_blueprint` `manage_level_structure.add_level_blueprint_node` `manage_level_structure.connect_level_blueprint_nodes` `manage_level_structure.remove_level_blueprint_node` `manage_level_structure.set_level_blueprint_pin_default` |
| `manage_level_structure.generate_dungeon` | `manage_level_structure` | `generate_dungeon` | write | write | none | `manage_level_structure.generate_dungeon` |
| `manage_level_structure.generate_scenario` | `manage_level_structure` | `generate_scenario` | write | write | none | `manage_level_structure.generate_scenario` |
| `manage_level_structure.get_level_structure_info` | `manage_level_structure` | `get_level_structure_info` | read | read | none | `manage_level_structure.get_level_structure_info` |
| `manage_level_structure.get_volumes_info` | `manage_level_structure` | `get_volumes_info` | read | read | none | `manage_level_structure.get_volumes_info` |
| `manage_level_structure.remove_volume` | `manage_level_structure` | `remove_volume` | destructive | destructive | explicit | `manage_level_structure.remove_volume` |
| `manage_level_structure.set_volume_properties` | `manage_level_structure` | `set_volume_properties` | write | write | none | `manage_level_structure.set_volume_properties` `manage_level_structure.set_volume_extent` `manage_level_structure.set_volume_bounds` |
| `manage_networking.add_legacy_mapping` | `manage_networking` | `manage_input` | write | write | none | `manage_networking.add_legacy_mapping` `manage_networking.add_legacy_action_mapping` `manage_networking.add_legacy_axis_mapping` |
| `manage_networking.add_local_player` | `manage_networking` | `manage_sessions` | write | write | none | `manage_networking.add_local_player` |
| `manage_networking.audit_input` | `manage_networking` | `manage_input` | read | read | none | `manage_networking.audit_input` |
| `manage_networking.audit_replication` | `manage_networking` | `manage_networking` | read | read | none | `manage_networking.audit_replication` |
| `manage_networking.check_authority` | `manage_networking` | `manage_networking` | read | read | none | `manage_networking.check_authority` `manage_networking.check_has_authority` `manage_networking.check_is_locally_controlled` |
| `manage_networking.configure_game_mode` | `manage_networking` | `manage_game_framework` | write | write | none | `manage_networking.configure_game_mode` `manage_networking.set_default_pawn_class` `manage_networking.set_player_controller_class` `manage_networking.set_game_state_class` `manage_networking.set_player_state_class` `manage_networking.set_hud_class` `manage_networking.configure_game_rules` `manage_networking.set_respawn_rules` `manage_networking.configure_spectating` |
| `manage_networking.configure_input` | `manage_networking` | `manage_input` | write | write | none | `manage_networking.configure_input` `manage_networking.create_input_action` `manage_networking.create_input_mapping_context` `manage_networking.add_mapping` `manage_networking.map_input_action` `manage_networking.set_input_trigger` `manage_networking.set_input_modifier` `manage_networking.enable_input_mapping` |
| `manage_networking.configure_iris` | `manage_networking` | `configure_iris` | write | write | none | `manage_networking.configure_iris` |
| `manage_networking.configure_lag_compensation` | `manage_networking` | `configure_lag_compensation` | write | write | none | `manage_networking.configure_lag_compensation` |
| `manage_networking.configure_online_services` | `manage_networking` | `configure_online_services` | write | write | none | `manage_networking.configure_online_services` |
| `manage_networking.configure_player_start` | `manage_networking` | `manage_game_framework` | write | write | none | `manage_networking.configure_player_start` |
| `manage_networking.configure_prediction` | `manage_networking` | `manage_networking` | write | write | none | `manage_networking.configure_prediction` `manage_networking.configure_client_prediction` `manage_networking.configure_movement_prediction` `manage_networking.configure_server_correction` `manage_networking.add_network_prediction_data` |
| `manage_networking.configure_replication` | `manage_networking` | `manage_networking` | write | write | none | `manage_networking.configure_replication` `manage_networking.set_property_replicated` `manage_networking.set_replication_condition` `manage_networking.set_replicated_using` `manage_networking.set_net_role` `manage_networking.set_net_dormancy` `manage_networking.set_always_relevant` `manage_networking.set_only_relevant_to_owner` `manage_networking.set_autonomous_proxy` `manage_networking.configure_net_priority` `manage_networking.configure_net_update_frequency` `manage_networking.configure_net_cull_distance` `manage_networking.configure_push_model` `manage_networking.configure_replicated_movement` `manage_networking.configure_replication_graph` `manage_networking.configure_net_driver` |
| `manage_networking.configure_rpc` | `manage_networking` | `manage_networking` | write | write | none | `manage_networking.configure_rpc` `manage_networking.create_rpc_function` `manage_networking.configure_rpc_validation` `manage_networking.set_rpc_reliability` |
| `manage_networking.configure_session` | `manage_networking` | `manage_sessions` | write | write | none | `manage_networking.configure_session` `manage_networking.configure_lan_play` `manage_networking.configure_session_interface` `manage_networking.configure_split_screen` `manage_networking.set_split_screen_type` |
| `manage_networking.configure_voice` | `manage_networking` | `manage_sessions` | write | write | none | `manage_networking.configure_voice` `manage_networking.enable_voice_chat` `manage_networking.configure_voice_settings` `manage_networking.mute_player` |
| `manage_networking.create_framework_class` | `manage_networking` | `manage_game_framework` | write | write | none | `manage_networking.create_framework_class` `manage_networking.create_game_mode` `manage_networking.create_game_state` `manage_networking.create_game_instance` `manage_networking.create_player_controller` `manage_networking.create_player_state` `manage_networking.create_hud_class` |
| `manage_networking.get_game_framework_info` | `manage_networking` | `manage_game_framework` | read | read | none | `manage_networking.get_game_framework_info` |
| `manage_networking.get_input_info` | `manage_networking` | `manage_input` | read | read | none | `manage_networking.get_input_info` |
| `manage_networking.get_networking_info` | `manage_networking` | `manage_networking` | read | read | none | `manage_networking.get_networking_info` |
| `manage_networking.get_sessions_info` | `manage_networking` | `manage_sessions` | read | read | none | `manage_networking.get_sessions_info` |
| `manage_networking.host_lan_server` | `manage_networking` | `manage_sessions` | write | write | none | `manage_networking.host_lan_server` `manage_networking.join_lan_server` |
| `manage_networking.make_hotfix` | `manage_networking` | `make_hotfix` | write | write | none | `manage_networking.make_hotfix` |
| `manage_networking.remove_legacy_mapping` | `manage_networking` | `manage_input` | destructive | destructive | explicit | `manage_networking.remove_legacy_mapping` `manage_networking.remove_legacy_action_mapping` `manage_networking.remove_legacy_axis_mapping` |
| `manage_networking.remove_local_player` | `manage_networking` | `manage_sessions` | destructive | destructive | explicit | `manage_networking.remove_local_player` |
| `manage_networking.remove_mapping` | `manage_networking` | `manage_input` | destructive | destructive | explicit | `manage_networking.remove_mapping` |
| `manage_networking.set_owner` | `manage_networking` | `manage_networking` | write | write | none | `manage_networking.set_owner` |
| `manage_networking.test_corrections` | `manage_networking` | `test_corrections` | write | write | none | `manage_networking.test_corrections` |
| `manage_networking.test_matchmaking` | `manage_networking` | `test_matchmaking` | write | write | explicit | `manage_networking.test_matchmaking` |
| `manage_networking.test_rollback` | `manage_networking` | `test_rollback` | write | write | none | `manage_networking.test_rollback` |
| `manage_networking.verify_hotfix` | `manage_networking` | `verify_hotfix` | read | read | none | `manage_networking.verify_hotfix` |
| `manage_networking.verify_iris` | `manage_networking` | `verify_iris` | read | read | none | `manage_networking.verify_iris` |
| `manage_networking.verify_lag_compensation` | `manage_networking` | `verify_lag_compensation` | read | read | none | `manage_networking.verify_lag_compensation` |
| `manage_networking.verify_online_services` | `manage_networking` | `verify_online_services` | read | read | none | `manage_networking.verify_online_services` |
| `manage_pcg.add_pcg_node` | `manage_pcg` | `add_pcg_node` | write | write | none | `manage_pcg.add_pcg_node` `manage_pcg.add_surface_sampler` `manage_pcg.add_spline_sampler` `manage_pcg.add_mesh_sampler` `manage_pcg.add_volume_sampler` `manage_pcg.add_static_mesh_spawner` `manage_pcg.add_actor_spawner` `manage_pcg.add_spline_spawner` `manage_pcg.add_density_filter` `manage_pcg.add_distance_filter` `manage_pcg.add_height_filter` `manage_pcg.add_slope_filter` `manage_pcg.add_bounds_filter` `manage_pcg.add_bounds_modifier` `manage_pcg.add_landscape_data_node` `manage_pcg.add_spline_data_node` `manage_pcg.add_actor_data_node` `manage_pcg.add_texture_data_node` `manage_pcg.add_volume_data_node` `manage_pcg.add_transform_points` `manage_pcg.add_copy_points` `manage_pcg.add_merge_points` `manage_pcg.add_project_to_surface` `manage_pcg.add_self_pruning` |
| `manage_pcg.compile_biome` | `manage_pcg` | `compile_biome` | write | write | none | `manage_pcg.compile_biome` |
| `manage_pcg.decompile_placement` | `manage_pcg` | `decompile_placement` | write | write | none | `manage_pcg.decompile_placement` |
| `manage_pcg.edit_pcg_graph` | `manage_pcg` | `create_pcg_graph` | write | write | none | `manage_pcg.edit_pcg_graph` `manage_pcg.create_pcg_graph` `manage_pcg.create_pcg_subgraph` `manage_pcg.connect_pcg_pins` `manage_pcg.set_pcg_node_settings` `manage_pcg.set_pcg_partition_grid_size` |
| `manage_pcg.execute_pcg_graph` | `manage_pcg` | `execute_pcg_graph` | write | write | none | `manage_pcg.execute_pcg_graph` |
| `manage_pcg.verify_biome` | `manage_pcg` | `verify_biome` | read | read | none | `manage_pcg.verify_biome` |
| `manage_sequence.bind_live_link_subject` | `manage_sequence` | `bind_live_link_subject` | write | write | none | `manage_sequence.bind_live_link_subject` |
| `manage_sequence.fix_replay_coverage` | `manage_sequence` | `fix_replay_coverage` | write | write | none | `manage_sequence.fix_replay_coverage` |
| `manage_sequence.make_ndisplay_config` | `manage_sequence` | `make_ndisplay_config` | write | write | none | `manage_sequence.make_ndisplay_config` |
| `manage_sequence.patch_dmx_fixtures` | `manage_sequence` | `patch_dmx_fixtures` | write | write | none | `manage_sequence.patch_dmx_fixtures` |
| `manage_sequence.verify_dmx_library` | `manage_sequence` | `verify_dmx_library` | read | read | none | `manage_sequence.verify_dmx_library` |
| `manage_sequence.verify_live_link` | `manage_sequence` | `verify_live_link` | read | read | none | `manage_sequence.verify_live_link` |
| `manage_sequence.verify_ndisplay_config` | `manage_sequence` | `verify_ndisplay_config` | read | read | none | `manage_sequence.verify_ndisplay_config` |
| `manage_sequence.verify_photo_mode` | `manage_sequence` | `verify_photo_mode` | write | write | none | `manage_sequence.verify_photo_mode` |
| `manage_sequence.verify_replay` | `manage_sequence` | `verify_replay` | write | write | none | `manage_sequence.verify_replay` |
| `manage_tools.cancel_task` | `manage_tools` | `cancel_task` | write | write | none | `manage_tools.cancel_task` |
| `manage_tools.create_connect_link` | `manage_tools` | `create_connect_link` | write | admin | elevated | `manage_tools.create_connect_link` |
| `manage_tools.disable_category` | `manage_tools` | `disable_category` | write | write | none | `manage_tools.disable_category` |
| `manage_tools.disable_tools` | `manage_tools` | `disable_tools` | write | write | none | `manage_tools.disable_tools` |
| `manage_tools.enable_category` | `manage_tools` | `enable_category` | write | write | none | `manage_tools.enable_category` |
| `manage_tools.enable_tools` | `manage_tools` | `enable_tools` | write | write | none | `manage_tools.enable_tools` |
| `manage_tools.get_playbook` | `manage_tools` | `get_playbook` | read | read | none | `manage_tools.get_playbook` |
| `manage_tools.get_remote_access` | `manage_tools` | `get_remote_access` | read | admin | none | `manage_tools.get_remote_access` |
| `manage_tools.get_status` | `manage_tools` | `get_status` | read | read | none | `manage_tools.get_status` |
| `manage_tools.get_task_result` | `manage_tools` | `get_task_result` | read | read | none | `manage_tools.get_task_result` |
| `manage_tools.list_categories` | `manage_tools` | `list_categories` | read | read | none | `manage_tools.list_categories` |
| `manage_tools.list_consent_windows` | `manage_tools` | `list_consent_windows` | read | read | none | `manage_tools.list_consent_windows` |
| `manage_tools.list_extensions` | `manage_tools` | `list_extensions` | read | read | none | `manage_tools.list_extensions` |
| `manage_tools.list_remote_apps` | `manage_tools` | `list_remote_apps` | read | admin | none | `manage_tools.list_remote_apps` |
| `manage_tools.list_tools` | `manage_tools` | `list_tools` | read | read | none | `manage_tools.list_tools` |
| `manage_tools.reset` | `manage_tools` | `reset` | write | write | none | `manage_tools.reset` |
| `manage_tools.revoke_consent_window` | `manage_tools` | `revoke_consent_window` | write | write | none | `manage_tools.revoke_consent_window` |
| `manage_tools.revoke_remote_app` | `manage_tools` | `revoke_remote_app` | write | admin | none | `manage_tools.revoke_remote_app` |
| `material.add_function_io` | `manage_asset` | `add_function_input` | write | write | explicit | `manage_asset.add_function_io` `manage_asset.add_function_input` `manage_asset.add_function_output` |
| `material.add_material_node` | `manage_asset` | `add_material_node` | write | write | explicit | `manage_asset.add_material_node` `manage_asset.add_custom_expression` `manage_asset.add_fresnel` `manage_asset.add_if` `manage_asset.add_math_node` `manage_asset.add_noise` `manage_asset.add_panner` `manage_asset.add_pixel_depth` `manage_asset.add_reflection_vector` `manage_asset.add_rotator` `manage_asset.add_scalar_parameter` `manage_asset.add_static_switch_parameter` `manage_asset.add_switch` `manage_asset.add_texture_coordinate` `manage_asset.add_texture_sample` `manage_asset.add_vector_parameter` `manage_asset.add_vertex_normal` `manage_asset.add_voronoi` `manage_asset.add_world_position` `manage_asset.use_material_function` `manage_asset.add_landscape_layer` `manage_asset.build_material_graph` |
| `material.compile_material` | `manage_asset` | `compile_material` | write | write | explicit | `manage_asset.compile_material` `manage_asset.rebuild_material` |
| `material.configure_layer_blend` | `manage_asset` | `configure_layer_blend` | write | write | explicit | `manage_asset.configure_layer_blend` |
| `material.connect_nodes` | `manage_asset` | `connect_nodes` | write | write | explicit | `manage_asset.connect_nodes` `manage_asset.connect_material_pins` |
| `material.create_material` | `manage_asset` | `create_material` | write | write | explicit | `manage_asset.create_material` `manage_asset.create_decal_material` `manage_asset.create_landscape_material` `manage_asset.create_post_process_material` `manage_asset.create_material_function` `manage_asset.create_parameter_collection` |
| `material.create_material_instance` | `manage_asset` | `create_material_instance` | write | write | explicit | `manage_asset.create_material_instance` |
| `material.delete_node` | `manage_asset` | `delete_node` | write | write | explicit | `manage_asset.delete_node` `manage_asset.remove_material_node` |
| `material.disconnect_nodes` | `manage_asset` | `disconnect_nodes` | write | write | explicit | `manage_asset.disconnect_nodes` `manage_asset.break_material_connections` |
| `material.get_material_info` | `manage_asset` | `get_material_info` | read | read | none | `manage_asset.get_material_info` `manage_asset.get_material_function_info` `manage_asset.find_node` `manage_asset.get_node_properties` `manage_asset.get_node_connections` `manage_asset.get_node_chain` `manage_asset.get_connected_subgraph` `manage_asset.get_material_node_details` |
| `material.set_material_parameter` | `manage_asset` | `set_material_parameter` | write | write | explicit | `manage_asset.set_material_parameter` `manage_asset.set_scalar_parameter_value` `manage_asset.set_vector_parameter_value` `manage_asset.set_texture_parameter_value` `manage_asset.set_static_switch_parameter_value` |
| `material.set_material_property` | `manage_asset` | `set_blend_mode` | write | write | explicit | `manage_asset.set_material_property` `manage_asset.set_blend_mode` `manage_asset.set_material_domain` `manage_asset.set_shading_model` `manage_asset.set_translucency_lighting_mode` `manage_asset.set_two_sided` `manage_asset.set_material_usage` |
| `material.set_node_position` | `manage_asset` | `set_node_position` | write | write | explicit | `manage_asset.set_node_position` |
| `material.update_custom_expression` | `manage_asset` | `update_custom_expression` | write | write | explicit | `manage_asset.update_custom_expression` |
| `sequence.cinematic.add_cinematic_track` | `manage_sequence` | `add_camera_cut_track` | write | write | none | `manage_sequence.add_cinematic_track` `manage_sequence.add_camera_cut_track` `manage_sequence.add_camera_shake_track` `manage_sequence.add_transform_track` `manage_sequence.add_property_track` `manage_sequence.add_skeletal_animation_track` `manage_sequence.add_material_parameter_track` `manage_sequence.add_particle_track` `manage_sequence.add_event_track` `manage_sequence.add_fade_track` `manage_sequence.add_level_visibility_track` `manage_sequence.add_shot_track` `manage_sequence.add_subsequence` |
| `sequence.cinematic.configure_cinematic` | `manage_sequence` | `configure_camera_settings` | write | write | none | `manage_sequence.configure_cinematic` `manage_sequence.configure_camera_settings` `manage_sequence.configure_camera_rig_crane` `manage_sequence.configure_camera_rig_rail` `manage_sequence.configure_shot_settings` |
| `sequence.cinematic.create_cinematic_asset` | `manage_sequence` | `create_cine_camera_actor` | write | write | none | `manage_sequence.create_cinematic_asset` `manage_sequence.create_cine_camera_actor` `manage_sequence.create_master_sequence` |
| `sequence.create` | `manage_sequence` | `create` | write | write | none | `manage_sequence.create` `manage_sequence.duplicate` `manage_sequence.rename` |
| `sequence.delete` | `manage_sequence` | `delete` | destructive | destructive | explicit | `manage_sequence.delete` `manage_sequence.remove_track` `manage_sequence.remove_keyframe` |
| `sequence.edit_sequence_bindings` | `manage_sequence` | `add_actor` | write | write | none | `manage_sequence.edit_sequence_bindings` `manage_sequence.add_actor` `manage_sequence.add_actors` `manage_sequence.add_camera` `manage_sequence.add_spawnable_from_class` `manage_sequence.remove_actors` |
| `sequence.edit_sequence_tracks` | `manage_sequence` | `add_track` | write | write | none | `manage_sequence.edit_sequence_tracks` `manage_sequence.add_track` `manage_sequence.add_section` `manage_sequence.add_keyframe` `manage_sequence.set_track_locked` `manage_sequence.set_track_muted` `manage_sequence.set_track_solo` `manage_sequence.set_section` |
| `sequence.get_metadata` | `manage_sequence` | `get_metadata` | read | read | none | `manage_sequence.get_metadata` |
| `sequence.get_properties` | `manage_sequence` | `get_properties` | read | read | none | `manage_sequence.get_properties` `manage_sequence.get_bindings` `manage_sequence.list_tracks` `manage_sequence.list_track_keys` `manage_sequence.list_track_types` `manage_sequence.list` `manage_sequence.open` |
| `sequence.media.create_media_asset` | `manage_sequence` | `create_media_source` | write | write | none | `manage_sequence.create_media_asset` `manage_sequence.create_media_source` `manage_sequence.create_media_player` `manage_sequence.create_media_playlist` `manage_sequence.create_media_texture` `manage_sequence.create_media_sound_component` |
| `sequence.media.play_media` | `manage_sequence` | `play_media` | write | write | none | `manage_sequence.play_media` `manage_sequence.pause_media` `manage_sequence.seek_media` |
| `sequence.mrq.cancel_render` | `manage_sequence` | `cancel_render` | write | write | none | `manage_sequence.cancel_render` |
| `sequence.mrq.configure_render_job` | `manage_sequence` | `configure_output_settings` | write | write | none | `manage_sequence.configure_render_job` `manage_sequence.configure_output_settings` `manage_sequence.configure_anti_aliasing` `manage_sequence.add_render_pass` `manage_sequence.configure_burn_ins` `manage_sequence.configure_console_variables` `manage_sequence.configure_render_camera` |
| `sequence.mrq.create_render_job` | `manage_sequence` | `create_render_job` | write | write | none | `manage_sequence.create_render_job` `manage_sequence.queue_render` `manage_sequence.start_render` `manage_sequence.remove_render_job` |
| `sequence.planner.audit_camera_path` | `manage_sequence` | `audit_camera_path` | read | read | none | `manage_sequence.audit_camera_path` |
| `sequence.planner.audit_sequence` | `manage_sequence` | `audit_sequence` | read | read | none | `manage_sequence.audit_sequence` |
| `sequence.planner.auto_edit` | `manage_sequence` | `auto_edit` | write | write | none | `manage_sequence.auto_edit` |
| `sequence.planner.compile_camera_path` | `manage_sequence` | `compile_camera_path` | write | write | none | `manage_sequence.compile_camera_path` |
| `sequence.planner.compile_coverage` | `manage_sequence` | `compile_coverage` | write | write | none | `manage_sequence.compile_coverage` |
| `sequence.planner.fly_through` | `manage_sequence` | `fly_through` | write | write | none | `manage_sequence.fly_through` |
| `sequence.planner.frame_shot` | `manage_sequence` | `frame_shot` | write | write | none | `manage_sequence.frame_shot` |
| `sequence.play` | `manage_sequence` | `play` | write | write | none | `manage_sequence.play` `manage_sequence.pause` `manage_sequence.stop` |
| `sequence.replay.configure_demo_settings` | `manage_sequence` | `configure_demo_settings` | write | write | none | `manage_sequence.configure_demo_settings` `manage_sequence.configure_killcam_duration` |
| `sequence.replay.play_demo` | `manage_sequence` | `play_demo` | write | write | none | `manage_sequence.play_demo` `manage_sequence.pause_demo` `manage_sequence.seek_demo` `manage_sequence.set_demo_playback_speed` `manage_sequence.start_demo_recording` `manage_sequence.stop_demo_recording` `manage_sequence.start_killcam` |
| `sequence.set_metadata` | `manage_sequence` | `set_metadata` | write | write | none | `manage_sequence.set_metadata` |
| `sequence.set_properties` | `manage_sequence` | `set_properties` | write | write | none | `manage_sequence.set_properties` `manage_sequence.set_display_rate` `manage_sequence.set_tick_resolution` `manage_sequence.set_playback_speed` `manage_sequence.set_view_range` `manage_sequence.set_work_range` |
| `sequence.take.configure_take_recorder` | `manage_sequence` | `configure_take_sources` | write | write | none | `manage_sequence.configure_take_recorder` `manage_sequence.configure_take_sources` `manage_sequence.configure_recorded_tracks` `manage_sequence.create_take_recorder_panel` `manage_sequence.start_recording` `manage_sequence.stop_recording` |
| `struct.delete_struct` | `manage_asset` | `delete_struct` | destructive | destructive | elevated | `manage_asset.delete_struct` `manage_asset.remove_struct_member` |
| `struct.edit_struct` | `manage_asset` | `create_struct` | write | write | explicit | `manage_asset.edit_struct` `manage_asset.create_struct` `manage_asset.add_struct_member` `manage_asset.rename_struct_member` `manage_asset.reorder_struct_members` `manage_asset.set_struct_member_default` `manage_asset.set_struct_member_metadata` `manage_asset.set_struct_member_type` `manage_asset.rename_struct` `manage_asset.duplicate_struct` `manage_asset.import_struct` `manage_asset.recompile_struct` `manage_asset.refresh_struct_dependencies` `manage_asset.set_instanced_struct_property` |
| `struct.get_struct` | `manage_asset` | `get_struct` | read | read | none | `manage_asset.get_struct` `manage_asset.read_struct` `manage_asset.list_struct_members` `manage_asset.list_structs` `manage_asset.search_struct_usage` `manage_asset.compare_structs` `manage_asset.export_struct` `manage_asset.get_instanced_struct_property` |
| `system_control.agent_changes` | `system_control` | `agent_changes` | read | read | none | `system_control.agent_changes` |
| `system_control.allocate_budgets` | `system_control` | `allocate_budgets` | write | write | none | `system_control.allocate_budgets` |
| `system_control.analyze_crashes` | `system_control` | `manage_insights` | read | read | none | `system_control.analyze_crashes` |
| `system_control.audit_budgets` | `system_control` | `audit_budgets` | read | read | none | `system_control.audit_budgets` |
| `system_control.audit_save_games` | `system_control` | `audit_save_games` | read | read | none | `system_control.audit_save_games` |
| `system_control.audit_save_system` | `system_control` | `audit_save_system` | read | read | none | `system_control.audit_save_system` |
| `system_control.audit_ship_readiness` | `system_control` | `audit_ship_readiness` | read | read | none | `system_control.audit_ship_readiness` |
| `system_control.branch` | `system_control` | `branch` | write | write | none | `system_control.branch` |
| `system_control.bundle_pipeline_cache` | `system_control` | `system_control` | write | write | none | `system_control.bundle_pipeline_cache` |
| `system_control.check_reload` | `system_control` | `check_reload` | write | write | none | `system_control.check_reload` |
| `system_control.compile_save_system` | `system_control` | `compile_save_system` | write | write | none | `system_control.compile_save_system` |
| `system_control.configure_display` | `system_control` | `console_command` | write | write | none | `system_control.configure_display` `system_control.set_resolution` `system_control.set_fullscreen` `system_control.set_quality` `system_control.set_cvar` `system_control.show_fps` `system_control.profile` |
| `system_control.configure_performance` | `system_control` | `set_scalability` | write | write | none | `system_control.configure_performance` `system_control.set_scalability` `system_control.set_frame_rate_limit` `system_control.set_resolution_scale` `system_control.set_vsync` `system_control.configure_lod` `system_control.configure_nanite` `system_control.configure_occlusion_culling` `system_control.configure_texture_streaming` `system_control.configure_world_partition` `system_control.enable_gpu_timing` `system_control.optimize_draw_calls` `system_control.optimize_shaders` `system_control.apply_baseline_settings` |
| `system_control.configure_rendering` | `system_control` | `system_control` | write | write | none | `system_control.configure_rendering` |
| `system_control.configure_xr` | `system_control` | `configure_xr` | write | write | none | `system_control.configure_xr` |
| `system_control.console_command` | `system_control` | `console_command` | write | write | none | `system_control.console_command` `system_control.execute_command` |
| `system_control.create_cpp_class` | `system_control` | `create_cpp_class` | write | write | none | `system_control.create_cpp_class` |
| `system_control.create_plugin` | `system_control` | `system_control` | write | write | none | `system_control.create_plugin` |
| `system_control.create_widget` | `system_control` | `manage_widget_authoring` | write | write | none | `system_control.create_widget` `system_control.add_widget_child` `system_control.show_widget` |
| `system_control.delete_output_file` | `system_control` | `delete_output_file` | destructive | destructive | explicit | `system_control.delete_output_file` |
| `system_control.edit_cpp_class` | `system_control` | `edit_cpp_class` | write | write | explicit | `system_control.edit_cpp_class` |
| `system_control.edit_save_game` | `system_control` | `edit_save_game` | destructive | destructive | explicit | `system_control.edit_save_game` |
| `system_control.enable_plugin` | `system_control` | `system_control` | write | write | none | `system_control.enable_plugin` `system_control.disable_plugin` |
| `system_control.execute_python` | `system_control` | `system_control` | write | write | explicit | `system_control.execute_python` |
| `system_control.fit_frame_budget` | `system_control` | `fit_frame_budget` | write | write | none | `system_control.fit_frame_budget` |
| `system_control.get_budgets` | `system_control` | `get_budgets` | read | read | none | `system_control.get_budgets` |
| `system_control.get_plugin_info` | `system_control` | `system_control` | read | read | none | `system_control.get_plugin_info` |
| `system_control.get_project_settings` | `system_control` | `system_control` | read | read | none | `system_control.get_project_settings` |
| `system_control.get_trace_status` | `system_control` | `manage_insights` | read | read | none | `system_control.get_trace_status` `system_control.analyze_trace` |
| `system_control.launch_build` | `system_control` | `system_control` | write | write | none | `system_control.launch_build` |
| `system_control.lease` | `system_control` | `lease` | write | write | none | `system_control.lease` |
| `system_control.list_capability_gaps` | `system_control` | `list_capability_gaps` | read | read | none | `system_control.list_capability_gaps` |
| `system_control.list_cpp_classes` | `system_control` | `list_cpp_classes` | read | read | none | `system_control.list_cpp_classes` |
| `system_control.list_game_features` | `system_control` | `system_control` | read | read | none | `system_control.list_game_features` |
| `system_control.list_output_files` | `system_control` | `list_output_files` | read | read | none | `system_control.list_output_files` |
| `system_control.list_plugins` | `system_control` | `system_control` | read | read | none | `system_control.list_plugins` |
| `system_control.list_recipes` | `system_control` | `list_recipes` | read | read | none | `system_control.list_recipes` |
| `system_control.list_save_games` | `system_control` | `list_save_games` | read | read | none | `system_control.list_save_games` |
| `system_control.list_write_contracts` | `system_control` | `list_write_contracts` | read | read | none | `system_control.list_write_contracts` |
| `system_control.lumen_update_scene` | `system_control` | `manage_render` | write | write | none | `system_control.lumen_update_scene` |
| `system_control.make_ugc_pack` | `system_control` | `make_ugc_pack` | write | write | none | `system_control.make_ugc_pack` |
| `system_control.merge_actors` | `system_control` | `merge_actors` | write | write | none | `system_control.merge_actors` |
| `system_control.mine_write_contracts` | `system_control` | `mine_write_contracts` | write | write | none | `system_control.mine_write_contracts` |
| `system_control.package_project` | `system_control` | `system_control` | write | write | none | `system_control.package_project` |
| `system_control.package_status` | `system_control` | `system_control` | read | read | none | `system_control.package_status` |
| `system_control.play_sound` | `system_control` | `play_sound_2d` | write | write | none | `system_control.play_sound` |
| `system_control.profile_performance` | `system_control` | `start_profiling` | write | write | none | `system_control.profile_performance` `system_control.start_profiling` `system_control.stop_profiling` `system_control.run_benchmark` `system_control.generate_memory_report` `system_control.show_stats` |
| `system_control.propose_recipe` | `system_control` | `propose_recipe` | read | read | none | `system_control.propose_recipe` |
| `system_control.prove_ledger` | `system_control` | `prove_ledger` | read | read | none | `system_control.prove_ledger` |
| `system_control.query_result` | `system_control` | `query_result` | read | read | none | `system_control.query_result` |
| `system_control.read_cpp_class` | `system_control` | `read_cpp_class` | read | read | none | `system_control.read_cpp_class` |
| `system_control.read_ledger` | `system_control` | `read_ledger` | read | read | none | `system_control.read_ledger` |
| `system_control.read_log` | `system_control` | `manage_logs` | read | read | none | `system_control.read_log` |
| `system_control.read_output_file` | `system_control` | `read_output_file` | read | read | none | `system_control.read_output_file` |
| `system_control.read_profile` | `system_control` | `read_profile` | read | read | none | `system_control.read_profile` |
| `system_control.remove_build_output` | `system_control` | `system_control` | destructive | destructive | explicit | `system_control.remove_build_output` |
| `system_control.remove_cpp_class` | `system_control` | `remove_cpp_class` | destructive | destructive | explicit | `system_control.remove_cpp_class` |
| `system_control.remove_plugin` | `system_control` | `system_control` | destructive | destructive | explicit | `system_control.remove_plugin` |
| `system_control.reprove` | `system_control` | `reprove` | read | read | none | `system_control.reprove` |
| `system_control.rollback_agent` | `system_control` | `rollback_agent` | destructive | destructive | explicit | `system_control.rollback_agent` |
| `system_control.run_build` | `system_control` | `manage_tests` | write | write | none | `system_control.run_build` `system_control.run_tests` `system_control.run_ubt` |
| `system_control.run_recipe` | `system_control` | `run_recipe` | destructive | destructive | elevated | `system_control.run_recipe` |
| `system_control.run_script` | `system_control` | `run_script` | destructive | destructive | elevated | `system_control.run_script` |
| `system_control.save_recipe` | `system_control` | `save_recipe` | write | write | none | `system_control.save_recipe` |
| `system_control.screenshot` | `system_control` | `control_editor` | read | read | none | `system_control.screenshot` |
| `system_control.set_budgets` | `system_control` | `set_budgets` | write | write | none | `system_control.set_budgets` |
| `system_control.set_game_feature_active` | `system_control` | `system_control` | write | write | none | `system_control.set_game_feature_active` |
| `system_control.set_project_setting` | `system_control` | `system_control` | write | write | none | `system_control.set_project_setting` |
| `system_control.set_project_thumbnail` | `system_control` | `system_control` | write | write | none | `system_control.set_project_thumbnail` |
| `system_control.snapshot_objects` | `system_control` | `snapshot_objects` | write | write | none | `system_control.snapshot_objects` |
| `system_control.start_session` | `system_control` | `manage_insights` | write | write | none | `system_control.start_session` `system_control.stop_session` `system_control.pause_session` `system_control.resume_session` `system_control.capture_insights_trace` `system_control.send_snapshot` `system_control.write_snapshot` `system_control.start_unreal_insights` |
| `system_control.subscribe` | `system_control` | `manage_logs` | write | write | none | `system_control.subscribe` `system_control.unsubscribe` `system_control.spawn_category` |
| `system_control.texture_residency` | `system_control` | `texture_residency` | read | read | none | `system_control.texture_residency` |
| `system_control.validate_assets` | `system_control` | `system_control` | read | read | none | `system_control.validate_assets` |
| `system_control.verify_build_distribution` | `system_control` | `verify_build_distribution` | read | read | none | `system_control.verify_build_distribution` |
| `system_control.verify_ledger` | `system_control` | `verify_ledger` | read | read | none | `system_control.verify_ledger` |
| `system_control.verify_platform` | `system_control` | `verify_platform` | read | read | none | `system_control.verify_platform` |
| `system_control.verify_ugc_pack` | `system_control` | `verify_ugc_pack` | read | read | none | `system_control.verify_ugc_pack` |
| `system_control.verify_xr` | `system_control` | `verify_xr` | read | read | none | `system_control.verify_xr` |
| `texture.adjust_texture` | `manage_asset` | `adjust_curves` | write | write | explicit | `manage_asset.adjust_texture` `manage_asset.adjust_curves` `manage_asset.adjust_levels` `manage_asset.blur` `manage_asset.sharpen` `manage_asset.desaturate` `manage_asset.invert` |
| `texture.configure_texture` | `manage_asset` | `set_compression_settings` | write | write | explicit | `manage_asset.configure_texture` `manage_asset.set_compression_settings` `manage_asset.set_lod_bias` `manage_asset.set_streaming_priority` `manage_asset.set_texture_group` `manage_asset.configure_virtual_texture` |
| `texture.create_texture` | `manage_asset` | `create_gradient_texture` | write | write | explicit | `manage_asset.create_texture` `manage_asset.create_gradient_texture` `manage_asset.create_noise_texture` `manage_asset.create_pattern_texture` `manage_asset.create_text_texture` `manage_asset.create_vector_texture` `manage_asset.create_ao_from_mesh` `manage_asset.create_normal_from_height` `manage_asset.resize_texture` `manage_asset.channel_pack` `manage_asset.channel_extract` `manage_asset.combine_textures` `manage_asset.create_texture_from_render_target` |
| `texture.export_texture` | `manage_asset` | `export_texture` | write | write | explicit | `manage_asset.export_texture` |
| `texture.get_texture_info` | `manage_asset` | `get_texture_info` | read | read | none | `manage_asset.get_texture_info` |
