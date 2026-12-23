/**
 * tests/unit/capability-records/asking-writes.test.ts
 *
 * Consent is for what a caller cannot take back. A plain write adds something, or changes what one undo gives back, so
 * it asks for nothing (records/shared/record-presets.ts); a grant for each of them cost a describe a call, and taught
 * whoever answers to agree without reading. These are the writes that do ask, each with what it can cost. Adding or
 * removing one is a decision about this list; a whole family of records once asked by a shared default nobody chose.
 */
import { describe, expect, it } from 'vitest';
import { CANONICAL_CAPABILITY_RECORDS } from '../../../src/tools/catalog/capabilities/generated/canonical-registry.generated.js';

const ALWAYS: Readonly<Record<string, string>> = {
  'asset.acquire_asset_locks': 'locks files for everybody else on the project',
  'asset.apply_graph_ir': 'takes nodes and wires away',
  'asset.clean_import': 'renames, moves and rewrites what was imported, with no undo step',
  'asset.edit_material_instance': 'reset_instance_parameters clears overrides, with no undo step',
  'asset.harden_mesh': 'rewrites the source geometry of a mesh and saves it',
  'asset.import_marketplace_asset': 'fetches from a store into the project',
  'asset.maintain_content': 'renames, migrates and rewrites assets in bulk, with no undo step',
  'asset.move': 'rewrites and saves every referencer, with no undo step',
  'asset.reimport': 'replaces the asset with what the source file holds now, with no undo step',
  'asset.release_asset_locks': 'gives up locks others wait for',
  'asset.rename': 'rewrites and saves every referencer, with no undo step',
  'asset.source_control': 'reaches the repository others share',
  'asset.sync_usd_stage': 'writes the files other programs read',
  'datatable.edit_data_table': 'import_rows can clear the table and set_row_struct drops columns, with no undo step',
  'manage_networking.test_matchmaking': 'reaches an online service',
  'manage_tools.create_connect_link': 'hands out access to the editor',
  'material.delete_node': 'takes nodes away',
  'material.disconnect_nodes': 'takes wires away',
  'struct.edit_struct': 'a member retyped or replaced loses the values assets stored for it',
  'system_control.edit_cpp_class': 'rewrites source files',
  'system_control.execute_python': 'runs any code',
  'texture.adjust_texture': 'rewrites the pixels, with no undo step',
  'texture.create_texture': 'refills a texture already at the path, with no undo step',
};

const WITH_A_PARAMETER: Readonly<Record<string, readonly string[]>> = {
  'asset.import': ['overwrite'],
  'asset.open_usd_stage': ['actorName'],
  'asset.process_asset': ['overwrite', 'replaceImportedLods'],
  'asset.share_material_parents': ['apply'],
  'asset.simplify_blueprint_graph': ['apply'],
  'asset.simplify_material_graph': ['apply'],
  'blueprint.write_graph_from_code': ['replace'],
  'enum.edit_enum': ['key'],
  'manage_pcg.decompile_placement': ['replace'],
  'system_control.save_recipe': ['destructive'],
  'texture.export_texture': ['overwrite'],
};

const writes = CANONICAL_CAPABILITY_RECORDS.filter((record) => record.behavior.effect === 'write');

describe('which writes ask for consent', () => {
  it('those that can cost what no undo gives back, and no other', () => {
    expect(writes.filter((record) => record.policy.consent !== 'none').map((record) => String(record.id)).sort())
      .toEqual(Object.keys(ALWAYS).sort());
  });

  it('others only with the one parameter that can, which they declare', () => {
    const raised = writes.filter((record) => record.policy.consentRaisedBy !== undefined);
    expect(Object.fromEntries(raised.map((record) => [String(record.id), Object.keys(record.policy.consentRaisedBy ?? {}).sort()])))
      .toEqual(WITH_A_PARAMETER);
    for (const record of raised) {
      expect(record.policy.consent, record.id).toBe('none');
      expect(Object.keys(record.schemas.input.properties ?? {}), record.id).toEqual(expect.arrayContaining(Object.keys(record.policy.consentRaisedBy ?? {})));
    }
  });
});
