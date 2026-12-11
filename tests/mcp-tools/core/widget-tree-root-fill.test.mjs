#!/usr/bin/env node
// manage_blueprint add_panel_widget on a widget Blueprint's root canvas: a panel added as the canvas's only child with
// no slot of its own fills the canvas (anchors 0,0 to 1,1, offsets 0), a second panel added beside it keeps the slot
// it was given, a panel given a slot is placed by it, a panel added to a root canvas emptied of its draft fills it, and
// so does a styled one (colour, padding, font size).
// Each widget Blueprint is made fresh, by both create actions.
// (tests/mcp-tools/core/widget-tree-root-fill.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/WidgetRootFill_${ts}`;
const PANELS = ['CanvasPanel', 'Overlay', 'VerticalBox', 'CanvasPanel', 'HorizontalBox', 'Overlay', 'CanvasPanel', 'VerticalBox'];

const testCases = [];
PANELS.forEach((type, i) => {
  const name = `WBP_Fill${i}`;
  const widget = `${DIR}/${name}`;
  testCases.push(i % 2
    ? { scenario: `Setup: widget ${i} (create_widget)`, toolName: 'system_control', arguments: { action: 'create_widget', name, savePath: DIR }, expected: 'success' }
    : { scenario: `Setup: widget ${i} (create_widget_blueprint)`, toolName: 'manage_blueprint', arguments: { action: 'create_widget_blueprint', widgetPath: widget }, expected: 'success' });
  testCases.push({
    scenario: `FILL: a ${type} as the root canvas's only child fills it`, toolName: 'manage_blueprint',
    arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: widget, tree: {
      type, name: `Layout${i}`, children: [
        { type: 'Border', name: `Card${i}`, color: [0.05 + i * 0.05, 0.09, 0.2, 0.95] },
        { type: 'TextBlock', name: `Title${i}`, text: `Panel ${i}`, fontSize: 18 + i },
      ] } },
    expected: 'success',
  });
  testCases.push({
    scenario: `BESIDE: a second panel beside it keeps its own slot`, toolName: 'manage_blueprint',
    arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: widget, tree: {
      type: 'Border', name: `Badge${i}`, color: [0.9, 0.6, 0.1, 1],
      slot: { anchors: [1, 0, 1, 0], alignment: [1, 0], position: [-20 - i, 20 + i], size: [120 + i * 4, 48] } } },
    expected: 'success',
  });
  if (i < 4) {
    testCases.push({
      scenario: `PLACED: a panel given a slot is placed by it`, toolName: 'manage_blueprint',
      arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: widget, tree: {
        type: 'SizeBox', name: `Box${i}`, slot: { position: [40 + i * 10, 300], size: [200, 60 + i] } } },
      expected: 'success',
    });
  }
});
// A layout drafted, removed and built again: the root canvas is the one the draft made, empty again, and the new
// panel, its only child with no slot of its own, fills it.
['CanvasPanel', 'Overlay', 'VerticalBox', 'CanvasPanel'].forEach((type, i) => {
  const widget = `${DIR}/WBP_Rebuild${i}`;
  testCases.push(
    i % 2
      ? { scenario: `Setup: rebuilt widget ${i} (create_widget)`, toolName: 'system_control', arguments: { action: 'create_widget', name: `WBP_Rebuild${i}`, savePath: DIR }, expected: 'success' }
      : { scenario: `Setup: rebuilt widget ${i} (create_widget_blueprint)`, toolName: 'manage_blueprint', arguments: { action: 'create_widget_blueprint', widgetPath: widget }, expected: 'success' },
    { scenario: `Setup: a draft layout ${i}`, toolName: 'manage_blueprint', arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: widget, tree: { type: 'CanvasPanel', name: `Draft${i}` } }, expected: 'success' },
    { scenario: `Setup: the draft removed`, toolName: 'manage_blueprint', arguments: { action: 'remove_widget', widgetPath: widget, slotName: `Draft${i}` }, expected: 'success' },
    {
      scenario: `REBUILD: a ${type} added to the emptied root canvas fills it`, toolName: 'manage_blueprint',
      arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: widget, tree: {
        type, name: `Layout${i}`, children: [
          { type: 'Border', name: `Card${i}`, color: [0.05, 0.09 + i * 0.05, 0.2, 0.95] },
        ] } },
      expected: 'success',
    },
  );
});
// A styled widget as the root canvas's only child fills it too: a tinted button with padding, a sized label, a tinted
// image. What the panel is styled with is no slot of its own.
[
  { type: 'Button', name: 'Play', color: [0.95, 0.72, 0.12, 1], padding: 12, children: [{ type: 'TextBlock', name: 'PlayText', text: 'PLAY', fontSize: 28 }] },
  { type: 'TextBlock', name: 'Banner', text: 'ROUND 1', fontSize: 64 },
  { type: 'Image', name: 'Backdrop', color: [0.1, 0.12, 0.3, 0.85] },
].forEach((tree, i) => {
  const widget = `${DIR}/WBP_Styled${i}`;
  testCases.push(
    { scenario: `Setup: styled widget ${i}`, toolName: 'system_control', arguments: { action: 'create_widget', name: `WBP_Styled${i}`, savePath: DIR }, expected: 'success' },
    { scenario: `STYLED: a ${tree.type} with style and no slot fills the root canvas`, toolName: 'manage_blueprint',
      arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: widget, tree }, expected: 'success' },
  );
});
testCases.push({ scenario: 'Cleanup', toolName: 'manage_asset', arguments: { action: 'bulk_delete', folderPath: DIR }, expected: 'success' });

runToolTests('widget-tree-root-fill', testCases);
