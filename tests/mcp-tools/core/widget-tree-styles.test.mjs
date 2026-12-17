#!/usr/bin/env node
// manage_blueprint add_panel_widget styles: buttons of many colours and paddings (one number, a pair, four sides),
// borders centred by their anchors and sized, text in buttons and boxes, each widget tree written into a widget
// Blueprint of its own and the tree read back. Bad trees are refused.
// (tests/mcp-tools/core/widget-tree-styles.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/WidgetStyles_${ts}`;
const R = 'structuredContent.result';

const COLORS = [[0.95, 0.72, 0.12, 1], [0.2, 0.5, 0.9, 1], [0.85, 0.15, 0.2, 1], [0.1, 0.75, 0.35, 1], [0.6, 0.25, 0.8, 1],
  [0.95, 0.45, 0.1, 1], [0.15, 0.8, 0.85, 1], [0.9, 0.9, 0.9, 1], [0.3, 0.3, 0.35, 1], [0.7, 0.55, 0.3, 1]];
const PADDINGS = [14, [10, 6], [4, 8, 4, 8], 22, [18, 9], 6, [12, 12, 20, 20], 30, [8, 4], 16];
const LABELS = ['PLAY', 'SHOP', 'QUIT', 'HEROES', 'EVENTS', 'RANKED', 'FRIENDS', 'SETTINGS', 'NEWS', 'STORE'];

const testCases = [];
for (let i = 0; i < COLORS.length; i++) {
  const widget = `${DIR}/WBP_Button${i}`;
  testCases.push({ scenario: `Setup: widget ${i}`, toolName: 'manage_blueprint', arguments: { action: 'create_widget_blueprint', widgetPath: widget }, expected: 'success' });
  testCases.push({ scenario: `ADD: a ${LABELS[i]} button, its own colour and padding`, toolName: 'manage_blueprint', arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: widget, tree: {
    type: 'CanvasPanel', name: `Root${i}`, children: [
      { type: 'Button', name: `Button${i}`, color: COLORS[i], padding: PADDINGS[i], slot: { position: [40 + i * 10, 40 + i * 30], size: [240 + i * 8, 80 + i * 2] },
        children: [{ type: 'TextBlock', name: `Label${i}`, text: LABELS[i], fontSize: 20 + i }] },
      { type: 'Border', name: `Card${i}`, color: [COLORS[i][0] * 0.3, COLORS[i][1] * 0.3, COLORS[i][2] * 0.3, 0.9],
        slot: { anchors: [0.5, 0.5, 0.5, 0.5], alignment: [0.5, 0.5], position: [0, 0], size: [500 + i * 20, 300 + i * 10] },
        children: [{ type: 'TextBlock', name: `Caption${i}`, text: `${LABELS[i]} menu`, fontSize: 14 + i }] },
    ] } }, expected: 'success', assertions: [
    { path: `${R}.widgetCount`, equals: 5, label: 'five widgets' },
  ] });
  testCases.push({ scenario: `READ: widget ${i} reads back`, toolName: 'manage_blueprint', arguments: { action: 'get_widget_info', widgetPath: widget }, expected: 'success' });
}
testCases.push(
  { scenario: 'ERROR: a tree with no type', toolName: 'manage_blueprint', arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: `${DIR}/WBP_Button0`, tree: { name: 'NoType' } }, expected: 'error' },
  { scenario: 'ERROR: a widget Blueprint that is not there', toolName: 'manage_blueprint', arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: `${DIR}/WBP_Missing`, tree: { type: 'Button', name: 'B' } }, expected: 'error' },
  { scenario: 'Cleanup', toolName: 'manage_asset', arguments: { action: 'bulk_delete', folderPath: DIR }, expected: 'success' },
);

runToolTests('widget-tree-styles', testCases);
