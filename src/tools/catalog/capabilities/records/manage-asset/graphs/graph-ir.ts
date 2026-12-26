// The graph IR: one form for the node graphs of Blueprints (every kind), Materials and Material Functions, Control
// Rigs, MetaSounds, Niagara systems and scripts, and PCG graphs. export reads it, diff turns one graph into ops that
// make another (against another asset, an IR document, or the asset's own saved file), apply makes the edits through
// each family's own editing API.

import type { CapabilityRecordSource } from '../../../model.js';
import { ASKING_WRITE_POLICY, arrObj, bool, ex, MEDIUM, num, READ, READ_POLICY, r, str, WRITE } from '../builder.js';
import { schema } from '../../shared/record-presets.js';

const ASSET_PATH = str('Canonical /Game asset path of a Blueprint, Material, Material Function, Control Rig, MetaSound, Niagara system or script, or PCG graph.');
const IR = { type: 'object', 'x-unreal-reflection-boundary': true, description: 'An IR document: asset, family (blueprint, material, control_rig, metasound, niagara, pcg) and graphs, each {name, nodes, edges}. A node is {id, kind, title, position, pins [{name, dir in|out, type, default}], props}; an edge is {fromNode, fromPin, toNode, toPin}.' };
const TARGET = {
  targetPath: str('Another asset of the same family to make this one match, its nodes matched by id, then by kind and wiring.'),
  target: IR,
  positions: bool('Also move matched nodes to where the target has them (default false: layout is left alone).'),
};
const OPS_DOC = 'Edits in order, each {op, graph, node, ...}: add_node (kind, or value: the family\'s copy text for the node; node names it for later ops, the reply gives its real id under added), remove_node, connect and disconnect (node.pin, an output, to toNode.toPin, an input), set_default (an input pin\'s value), set_prop (a node setting: an expression\'s or a PCG node\'s property, an EdGraph node\'s comment), move_node (position [x, y]).';
const STATS = {
  family: str('The graph family.'),
  matchedById: num('Nodes matched by id (the same asset\'s two versions).'),
  matchedByShape: num('Nodes matched by kind and wiring (another asset).'),
  added: num('Nodes the target has and the asset has not.'),
  removed: num('Nodes the asset has and the target has not.'),
};

export const GRAPH_IR_RECORDS: readonly CapabilityRecordSource[] = [
  r('export_graph_ir', 'asset', 'Read the node graphs of a Blueprint, Material, Control Rig, MetaSound, Niagara asset or PCG graph in one form for all of them: graphs of nodes (id, kind, title, position, pins with their types and defaults, settings) and edges from an output pin to an input pin.',
    schema({ assetPath: ASSET_PATH, graph: str('Only this graph (EventGraph, a function\'s name, an emitter\'s name); omitted, all of them. One the asset lacks is GRAPH_NOT_FOUND, naming those it has.'),
      outline: bool('Only each graph\'s name and size (graphs), no ir: what to name in graph when the whole asset is too large to answer at once.') }, ['assetPath']),
    schema({ success: bool('Operation succeeded.'), graphs: arrObj('Every graph of the asset: name, nodes, edges.'), ir: IR }, ['success']),
    READ, READ_POLICY, MEDIUM,
    { topics: ['graph ir', 'export graph', 'node graph', 'read blueprint graph', 'read material graph', 'read metasound graph', 'read pcg graph', 'read control rig graph'],
      whenToUse: ['The nodes and wiring of any node-graph asset are wanted in one form, to compare, transform or rebuild them.'],
      whenNotToUse: ['A Blueprint\'s logic is wanted as readable code (use blueprint.read_graph_code).', 'Only an asset\'s package references are wanted (use asset.inspect_asset with lookup graph).'],
      examples: [ex('Read a material graph', { assetPath: '/Game/Materials/M_Rock' }, {
        success: true, ir: { asset: '/Game/Materials/M_Rock.M_Rock', family: 'material', graphs: [{ name: 'Expressions', nodes: [
          { id: '6B1E0F2A9C4D4E5F8A7B6C5D4E3F2A1B', kind: 'MaterialExpressionConstant3Vector', title: 'Constant3Vector', position: [-400, 0], pins: [{ name: '', dir: 'out', type: 'output' }], props: { Constant: '(R=0.4,G=0.3,B=0.2,A=0)' } },
          { id: 'Material', kind: 'MaterialOutput', title: 'M_Rock', position: [0, 0], pins: [{ name: 'MP_BaseColor', dir: 'in', type: 'input' }] }],
          edges: [{ fromNode: '6B1E0F2A9C4D4E5F8A7B6C5D4E3F2A1B', fromPin: '', toNode: 'Material', toPin: 'MP_BaseColor' }] }] },
      })] }
  ),

  r('diff_graph_ir', 'asset', 'Compare a node-graph asset with its saved file (its unsaved graph edits), with another asset of the same family, or with an IR document, as the ops that would turn it into the other side. Read-only.',
    schema({ assetPath: ASSET_PATH, ...TARGET }, ['assetPath']),
    schema({
      success: bool('Operation succeeded.'),
      against: str('What it was compared with: its saved file, the targetPath asset, or the given IR.'),
      identical: bool('True when no op is needed and both sides have the same graphs.'),
      ops: arrObj(OPS_DOC),
      ...STATS,
      graphsOnlyInAsset: { type: 'array', items: { type: 'string' }, description: 'Graphs only the asset has; ops do not delete whole graphs.' },
      graphsOnlyInTarget: { type: 'array', items: { type: 'string' }, description: 'Graphs only the target has; ops do not make whole graphs.' },
    }, ['success']),
    READ, READ_POLICY, MEDIUM,
    { topics: ['graph diff', 'compare graphs', 'unsaved graph changes', 'what changed in the graph'],
      whenToUse: ['What changed in a graph since it was saved, or how two graphs of one family differ, must be known as applicable edits.'],
      whenNotToUse: ['Class defaults, components or DataTable rows are compared (use asset.inspect_asset with lookup diff).'],
      examples: [ex('List a Blueprint\'s unsaved graph edits as ops', { assetPath: '/Game/Blueprints/BP_Door' }, {
        success: true, against: 'its saved file', identical: false, family: 'blueprint', matchedById: 12, matchedByShape: 0, added: 0, removed: 1,
        ops: [{ op: 'remove_node', graph: 'EventGraph', node: '4C2F0A9B8E7D4C3BA2F1E0D9C8B7A6F5' }], graphsOnlyInAsset: [], graphsOnlyInTarget: [],
      })] }
  ),

  r('apply_graph_ir', 'asset', 'Edit a node-graph asset by ops (add, remove, connect, disconnect, set a default or a setting, move), or make it match a target (another asset of the family, an IR document, or with revertToSaved its saved file), through each family\'s own editing API, then compile it. Ops stop at the first that fails; the ones before it stay applied and are reported.',
    schema({
      assetPath: ASSET_PATH,
      ops: arrObj(OPS_DOC),
      ...TARGET,
      revertToSaved: bool('Make the graphs match the asset\'s saved file again.'),
      save: bool('Save the asset after a full apply (default false: it is left dirty).'),
    }, ['assetPath'], ['ops', 'targetPath', 'target', 'revertToSaved']),
    schema({
      success: bool('Every op applied.'),
      family: str('The graph family.'),
      applied: num('Ops applied.'),
      total: num('Ops given or diffed.'),
      added: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Each add_node\'s node name -> the id the family gave the new node.' },
      failedOp: num('Index of the op that failed.'),
      failed: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'The op that failed.' },
      error: str('Why it failed.'),
      against: str('With a target: what the asset was made to match.'),
      remaining: num('With a target: ops still between the asset and the target after the apply (0: they match).'),
      remainingOps: arrObj('With a target: those ops.'),
      saved: bool('True when the asset was saved.'),
    }, ['success']),
    WRITE, ASKING_WRITE_POLICY, MEDIUM,
    { topics: ['apply graph edits', 'graph ops', 'copy graph', 'revert graph', 'rebuild graph'],
      whenToUse: ['A graph must be edited as data, made to match another asset\'s graph or an IR document, or put back to its saved state.'],
      whenNotToUse: ['A Blueprint function is written as code (use blueprint.write_graph_code).', 'A whole graph must be made or deleted; ops edit the graphs both sides have.'],
      examples: [ex('Wire a constant into a material\'s roughness', { assetPath: '/Game/Materials/M_Rock', ops: [
        { op: 'add_node', graph: 'Expressions', node: 'rough', kind: 'MaterialExpressionConstant', position: [-300, 200] },
        { op: 'set_prop', graph: 'Expressions', node: 'rough', pin: 'R', value: '0.8' },
        { op: 'connect', graph: 'Expressions', node: 'rough', pin: '', toNode: 'Material', toPin: 'MP_Roughness' }] }, {
        success: true, family: 'material', applied: 3, total: 3, added: { rough: '9D8C7B6A5F4E4D3C2B1A0F9E8D7C6B5A' }, saved: false,
      })] }
  ),
];
