// DataTable records: create, row-struct binding, row CRUD, import, clear
// (issue #struct-ecosystem).

import type { CapabilityRecordSource } from '../../model.js';
import { ASKING_WRITE_POLICY, arrObj, bool, DESTRUCTIVE, DESTRUCTIVE_POLICY, ex, LOW, MEDIUM, NON_IDEMPOTENT, READ, READ_POLICY, r, str, WRITE } from './builder.js';
import { schema } from '../shared/record-presets.js';

const DT_PATH = str('Asset path of the DataTable (e.g. /Game/DataTables/DT_MyTable).');
const ROW_STRUCT = str('Asset path of the row UScriptStruct.');
const ROW_NAME = str('Name of the row.');
// Every DataTable write reads `save` (McpDataTableSaveIfRequested) and
// defaults it to true: an edit kept only in memory died with the editor.
const SAVE = bool('Persist the asset to disk. Defaults to true; pass false to keep the change in memory only.');
const MIGRATE = bool('Re-import the existing rows under the new struct (default true); rows that do not fit are reported in invalidRows.');
const CLEAR_ROWS = bool('Drop every existing row first (default false): before an import, or instead of migrating rows to a new row struct.');
const OK = schema({ success: bool('Operation succeeded.'), details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' } }, ['success']);

const DT = '/Game/DataTables/DT_Weapons';
const ROW = '/Game/Structs/S_WeaponRow';
const DONE = { success: true };

export const DATATABLE_RECORDS: readonly CapabilityRecordSource[] = [
  r('create_data_table', 'datatable', 'Create a new DataTable asset.', schema({ name: str('Name of the new data table (create) or row struct (create_row_struct).'), path: str('Package path of the new asset: default /Game/DataTables for a table, /Game/Structs for a row struct.'), dataTablePath: str('Asset path of the data table: the one to create (create, in place of name and path), or the one every other edit writes, e.g. /Game/DataTables/DT_Weapons.'), rowStructPath: str('Asset path of a row struct: the one the table is bound to (create, set_row_struct), or the new struct (create_row_struct, in place of name and path).'), save: SAVE }, ['rowStructPath'], ['name', 'dataTablePath']), OK, WRITE, ASKING_WRITE_POLICY, MEDIUM,
    { examples: [ex('Create a weapons DataTable', { name: 'DT_Weapons', path: '/Game/DataTables', rowStructPath: ROW }, DONE)],
      whenToUse: ['A new DataTable is needed to hold rows of game data such as weapon stats or item lists; the row struct must already exist.'],
      whenNotToUse: ['A copy of an existing table is wanted, rows included (use asset.duplicate).'] }),
  r('set_data_table_row_struct', 'datatable', 'Bind a row UScriptStruct to an existing DataTable.', schema({ dataTablePath: DT_PATH, rowStructPath: ROW_STRUCT, migrateExistingRows: MIGRATE, clearExisting: CLEAR_ROWS, save: SAVE }, ['dataTablePath', 'rowStructPath']), OK, WRITE, ASKING_WRITE_POLICY, LOW,
    { examples: [ex('Bind the row struct after creation', { dataTablePath: DT, rowStructPath: ROW }, DONE)],
      whenToUse: ['A table must be bound to a different row struct; existing rows are migrated unless clearExisting drops them.'],
      whenNotToUse: ['The struct itself needs new or changed columns first (use struct.edit_struct).'] }),
  r('create_row_struct', 'datatable', 'Create a new UScriptStruct suitable as a DataTable row type.', schema({ name: str('Struct name.'), path: str('Package path (default /Game/Structs).'), rowStructPath: str('Full asset path of the new struct, e.g. /Game/Structs/S_WeaponRow; alternative to name and path.'), members: arrObj('The columns of the new row struct, each { name, type } (or memberName, memberType) with optional defaultValue, tooltip and metadata. type takes Bool, Int, Float, String, Name, Text, Vector, Rotator, Transform, Object, SoftObject, Class, SoftClass, Enum:<Name> or Struct:<Path>, or a container: Array:..., Set:..., Map:<K>,<V>. Without members the struct keeps one placeholder member.'), save: SAVE }, [], ['name', 'rowStructPath']), OK, WRITE, ASKING_WRITE_POLICY, MEDIUM,
    { examples: [ex('Create a weapon row struct', { name: 'S_WeaponRow', path: '/Game/Structs', members: [{ memberName: 'Damage', memberType: 'Float' }] }, DONE)],
      whenToUse: ['A new struct with named, typed columns is needed as the row type of a table.'],
      whenNotToUse: ['An existing struct only needs columns added, renamed or retyped (use struct.edit_struct).'] }),
  r('get_row_struct', 'datatable', 'Retrieve the row UScriptStruct bound to a DataTable.', schema({ dataTablePath: DT_PATH }, ['dataTablePath']), OK, READ, READ_POLICY, LOW,
    { examples: [ex('Read which struct backs a table', { dataTablePath: DT }, DONE)],
      whenToUse: ['The row struct behind a table must be identified before rows are added or read.'],
      whenNotToUse: ['The columns and types of that struct must be read (use struct.get_struct).'] }),
  r('set_struct_as_row_struct', 'datatable', 'Set an existing UScriptStruct as the row struct for a DataTable (a user-defined struct is validated and compiled first).', schema({ dataTablePath: DT_PATH, rowStructPath: ROW_STRUCT, migrateExistingRows: MIGRATE, clearExisting: CLEAR_ROWS, save: SAVE }, ['dataTablePath', 'rowStructPath']), OK, WRITE, ASKING_WRITE_POLICY, LOW,
    { examples: [ex('Repoint a table at an existing struct', { dataTablePath: DT, rowStructPath: ROW }, DONE)],
      whenToUse: ['A table must be bound to a different row struct; existing rows are migrated unless clearExisting drops them.'],
      whenNotToUse: ['The struct itself needs new or changed columns first (use struct.edit_struct).'] }),
  r('add_data_table_row', 'datatable', 'Add a row named rowName to a DataTable from rowData (column names as the row struct spells them; columns left out take the row struct defaults). A taken name is ROW_ALREADY_EXISTS, data the struct refuses INVALID_ROW_DATA. One undo step (the undo block in the reply says so); the table is saved unless save is false (saved).', schema({ dataTablePath: DT_PATH, rowName: ROW_NAME, rowData: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Row data key/value map.' }, save: SAVE }, ['dataTablePath', 'rowName', 'rowData']), OK, WRITE, ASKING_WRITE_POLICY, LOW,
    { examples: [ex('Add a rifle row', { dataTablePath: DT, rowName: 'Rifle', rowData: { Damage: 32, FireRate: 0.12 } }, DONE)],
      whenToUse: ['A new row must be added by name; columns left out of rowData take the row struct defaults.'],
      whenNotToUse: ['The row must be read or listed, not written (use datatable.inspect_data_table).'] }),
  r('get_data_table_row', 'datatable', 'Retrieve a row from a DataTable by name.', schema({ dataTablePath: DT_PATH, rowName: ROW_NAME }, ['dataTablePath', 'rowName']), OK, READ, READ_POLICY, LOW,
    { examples: [ex('Read the rifle row', { dataTablePath: DT, rowName: 'Rifle' }, DONE)],
      whenToUse: ['One row must be read by name to check its column values; a missing row comes back as found false.'],
      whenNotToUse: ['The DataTable asset itself, not its rows, must be examined (use asset.inspect_asset).'] }),
  r('update_data_table_row', 'datatable', 'Change columns of an existing DataTable row: the columns rowData names change, the others keep their values. One undo step (the undo block in the reply says so); the table is saved unless save is false (saved).', schema({ dataTablePath: DT_PATH, rowName: ROW_NAME, rowData: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Updated row data.' }, save: SAVE }, ['dataTablePath', 'rowName', 'rowData']), OK, NON_IDEMPOTENT, ASKING_WRITE_POLICY, LOW,
    { examples: [ex('Rebalance the rifle damage', { dataTablePath: DT, rowName: 'Rifle', rowData: { Damage: 28 } }, DONE)],
      whenToUse: ['Some columns of an existing row must change while the columns not named keep their values.'],
      whenNotToUse: ['A row must be removed instead of changed (use datatable.delete_data_table_row).'] }),
  r('delete_data_table_row', 'datatable', 'Delete the row rowName from a DataTable; a name the table lacks is ROW_NOT_FOUND. One undo step (the undo block in the reply says so); the table is saved unless save is false (saved).', schema({ dataTablePath: DT_PATH, rowName: ROW_NAME, save: SAVE }, ['dataTablePath', 'rowName']), OK, { ...DESTRUCTIVE, longRunning: false }, DESTRUCTIVE_POLICY, LOW,
    { examples: [ex('Remove a retired weapon row', { dataTablePath: DT, rowName: 'Musket' }, DONE)],
      whenToUse: ['One named row must be removed from a table; a rowName that does not exist is reported as ROW_NOT_FOUND.'],
      whenNotToUse: ['The whole DataTable asset must be deleted, not one row (use asset.delete).', 'A row must be changed rather than removed (use datatable.edit_data_table).'] }),
  r('list_data_table_rows', 'datatable', 'List all rows in a DataTable.', schema({ dataTablePath: DT_PATH }, ['dataTablePath']), OK, READ, READ_POLICY, LOW,
    { examples: [ex('List every weapon row', { dataTablePath: DT }, DONE)],
      whenToUse: ['Every row and its values must be seen at once; a large table comes a page at a time, and rowCount is its total.'],
      whenNotToUse: ['The DataTable asset must first be found in the project (use asset.query_asset).'] }),
  r('import_data_table_rows', 'datatable', 'Import multiple rows into a DataTable from an array.', schema({ dataTablePath: DT_PATH, rows: arrObj('Rows to import, each { rowName: <name>, rowData: { <field>: <value>, ... } }. The field names inside rowData are the row struct own property names, e.g. { rowName: ArcRifle, rowData: { DisplayName: Arc Rifle, Damage: 42 } }. A flat entry such as { rowName, Damage } is rejected as missing rowData. Rows kept in a JSON file (Saved/Imports) go in from a script: :rows (system_control.read_output_file :path "Saved/Imports/rows.json" :asJson true).data.'), clearExisting: CLEAR_ROWS, save: SAVE }, ['dataTablePath', 'rows']), OK, WRITE, ASKING_WRITE_POLICY, MEDIUM,
    { examples: [ex('Replace the table contents in bulk', { dataTablePath: DT, rows: [{ rowName: 'Pistol', rowData: { Damage: 18 } }, { rowName: 'Rifle', rowData: { Damage: 32 } }], clearExisting: true }, DONE)],
      whenToUse: ['Many rows must be loaded in one call; each named row is replaced whole and columns it omits reset to defaults.'],
      whenNotToUse: ['The table only needs emptying, with nothing loaded afterwards (use datatable.delete_data_table_row with deleteScope=all).'] }),
  r('clear_data_table_rows', 'datatable', 'Clear all rows from a DataTable.', schema({ dataTablePath: DT_PATH, save: SAVE }, ['dataTablePath']), OK, { ...DESTRUCTIVE, longRunning: false }, DESTRUCTIVE_POLICY, LOW,
    { examples: [ex('Empty a table before reimport', { dataTablePath: DT }, DONE)],
      whenToUse: ['Every row must go while the table asset and its row struct stay, with nothing loaded afterwards.'],
      whenNotToUse: ['The table asset itself must go, not just its rows (use asset.delete).', 'The table is being reloaded with new rows (use datatable.edit_data_table with edit=import_rows and clearExisting=true, which validates first).'] })
];
