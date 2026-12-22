#!/usr/bin/env node
// manage_blueprint compile_ui_theme and audit_ui_theme: a menu and a HUD built off any theme (stray colours, sizes
// and paddings) are styled by a solved theme and proved; the theme is reused, a light one solved, and a menu restyled
// by hand afterwards fails the audit on what was changed. Kept as a Play test, the theme is judged as the running game
// draws the widgets (each put on the screen by the test), and the hand edit fails it there too. Bad requests are refused.
// (tests/mcp-tools/core/compile-ui-theme.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/UiTheme_${ts}`;
const MENU = `${DIR}/WBP_Menu`;
const HUD = `${DIR}/WBP_Hud`;
const THEME = `${DIR}/BP_UITheme`;
const LIGHT = `${DIR}/BP_UIThemeLight`;
const ART = `${DIR}/WBP_Art`;
const LOOK = '/Engine/EngineMaterials/WorldGridMaterial';
const R = 'structuredContent.result';
const ruleClean = (prefix, rule) => ({ path: `${prefix}.rules.${rule}.failed`, equals: 0, label: `${rule} holds` });

const testCases = [
  // A level of its own, saved: a kept Play test opens it again.
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `UiTheme_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: a menu', toolName: 'manage_blueprint', arguments: { action: 'create_widget_blueprint', widgetPath: MENU }, expected: 'success' },
  { scenario: 'Setup: a HUD', toolName: 'manage_blueprint', arguments: { action: 'create_widget_blueprint', widgetPath: HUD }, expected: 'success' },
  { scenario: 'Setup: the menu, off any theme', toolName: 'manage_blueprint', arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: MENU, tree: {
    type: 'Border', name: 'Panel', color: [0.3, 0.3, 0.32, 1], padding: [13, 13, 13, 13], slot: { anchors: [0.5, 0.5, 0.5, 0.5], alignment: [0.5, 0.5], autoSize: true },
    children: [{ type: 'VerticalBox', name: 'Stack', children: [
      { type: 'TextBlock', name: 'Title', text: 'CLOUDBREAK', fontSize: 41, typeface: 'Bold', color: [0.9, 0.2, 0.1, 1], slot: { padding: [0, 0, 0, 11] } },
      { type: 'TextBlock', name: 'Blurb', text: 'Season two is live', fontSize: 17, color: [0.55, 0.55, 0.55, 1], slot: { padding: [0, 0, 0, 7] } },
      { type: 'TextBlock', name: 'Hint', text: 'Press any key', fontSize: 11, color: [0.25, 0.25, 0.25, 1] },
      { type: 'Button', name: 'PlayButton', slot: { padding: [0, 19, 0, 0] }, children: [{ type: 'TextBlock', name: 'PlayLabel', text: 'PLAY', fontSize: 23, color: [0, 0, 0, 1] }] },
      { type: 'ProgressBar', name: 'XpBar', percent: 0.4, color: [0.1, 0.9, 0.2, 1], slot: { padding: [0, 9, 0, 0] } },
    ] }],
  } }, expected: 'success' },
  { scenario: 'Setup: the HUD, off any theme', toolName: 'manage_blueprint', arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: HUD, tree: {
    type: 'Border', name: 'HudPanel', color: [0.8, 0.8, 0.8, 1], padding: [5, 5, 5, 5], slot: { anchors: [0, 0, 0, 0], position: [40, 40], autoSize: true },
    children: [{ type: 'TextBlock', name: 'Health', text: 'HP 100', fontSize: 20, color: [0.95, 0.95, 0.95, 1] }],
  } }, expected: 'success' },
  { scenario: 'ERROR: no theme yet', toolName: 'manage_blueprint', arguments: { action: 'audit_ui_theme', themePath: THEME, widgetPaths: [MENU] }, expected: 'error|NOT_FOUND' },
  { scenario: 'COMPILE: a dark theme from one colour, styling both', toolName: 'manage_blueprint', arguments: { action: 'compile_ui_theme', themePath: THEME, widgetPaths: [MENU, HUD], primaryColor: '#E4572E', mode: 'dark', keepPlayTest: true, playTestHoldSeconds: 2 }, expected: 'success', timeoutMs: 180000, captureResult: { key: 'themeTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.playTest.kept`, equals: true, label: 'kept as a Play test' },
    { path: `${R}.playTest.holdSeconds`, equals: 2, label: 'held 2 s, as playTestHoldSeconds asks' },
    { path: `${R}.playTest.spawn`, length: 2, label: 'both widgets put on the screen' },
    { path: `${R}.playTest.expect.0`, includes: 'inPlay WBP_Menu.', label: 'the menu judged as drawn' },
    // pass in an editor that draws; unproven in one run without a renderer (its render rule cannot draw).
    { path: `${R}.verdict`, notIncludes: 'fail', label: 'nothing broken' },
    { path: `${R}.reused`, equals: false, label: 'solved' },
    { path: `${R}.theme.typeScale.2.points`, equals: 18, label: 'Body at the base size' },
    { path: `${R}.theme.bodyContrastAchieved`, equals: true, label: 'body text at 7:1' },
    { path: `${R}.widgets.0.textsResized`, equals: 3, label: 'three of the menu texts resized' },
    { path: `${R}.widgets.0.paddingsSnapped`, gte: 4, label: 'its paddings snapped' },
    ruleClean(`${R}.proof`, 'theme'), ruleClean(`${R}.proof`, 'conformance'), ruleClean(`${R}.proof`, 'contrast'), ruleClean(`${R}.proof`, 'render'),
  ] },
  { scenario: 'AUDIT: the styled widgets keep to it', toolName: 'manage_blueprint', arguments: { action: 'audit_ui_theme', themePath: THEME, widgetPaths: [MENU, HUD], resolutions: ['1920x1080', '1280x720'] }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: `${R}.texts`, equals: 5, label: 'five texts' },
    { path: `${R}.rules.conformance.checked`, gte: 15, label: 'every widget checked' },
    ruleClean(R, 'theme'), ruleClean(R, 'conformance'), ruleClean(R, 'contrast'), ruleClean(R, 'render'),
  ] },
  { scenario: 'RUN: the game draws both widgets in the theme', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:themeTest}'] }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' },
  ] },
  // The widget reader itself: shown and read, with the menu put on the screen by the test.
  { scenario: 'RUN: a widget on the screen is visible and read', toolName: 'control_editor', arguments: { action: 'run_play_tests', spawn: [{ class: MENU }], assertions: ['inPlay WBP_Menu.Title visible', 'inPlay WBP_Menu visible', 'inPlay WBP_Menu.Title.Font.Size >= 12'], holdSeconds: 1 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' },
    { path: `${R}.results.0.assertions.0.actual`, includes: 'is drawn', label: 'the title is drawn' },
  ] },
  { scenario: 'COMPILE: no colour asked, the theme is reused', toolName: 'manage_blueprint', arguments: { action: 'compile_ui_theme', themePath: THEME, widgetPaths: [HUD] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.reused`, equals: true, label: 'reused' },
    { path: `${R}.theme.colors.Primary`, exists: true, label: 'its colours' },
  ] },
  { scenario: 'COMPILE: a light theme from a yellow', toolName: 'manage_blueprint', arguments: { action: 'compile_ui_theme', themePath: LIGHT, primaryColor: '#FACC15', accentColor: '#0EA5E9', mode: 'light', minContrast: 4.5, bodyContrast: 7, uiContrast: 3, baseFontSize: 16, scaleRatio: 1.2, minFontSize: 11, spacingUnit: 4 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.theme.mode`, equals: 'light', label: 'light' },
    { path: `${R}.theme.typeScale.2.points`, equals: 16, label: 'Body at 16' },
    { path: `${R}.theme.spacing.2`, equals: 4, label: 'the unit' },
    ruleClean(`${R}.proof`, 'theme'),
  ] },
  { scenario: 'Setup: the title restyled by hand, off the theme', toolName: 'manage_blueprint', arguments: { action: 'set_style', widgetPath: MENU, slotName: 'Title', colorAndOpacity: { r: 0.05, g: 0.05, b: 0.05, a: 1 }, fontSize: 30 }, expected: 'success' },
  { scenario: 'Setup: the blurb moved off the spacing scale', toolName: 'manage_blueprint', arguments: { action: 'set_margin', widgetPath: MENU, slotName: 'Blurb', left: 0, top: 0, right: 0, bottom: 5 }, expected: 'success' },
  { scenario: 'Setup: the menu compiled with the hand edits', toolName: 'manage_blueprint', arguments: { action: 'compile', blueprintPath: MENU }, expected: 'success' },
  { scenario: 'RUN: the game draws the hand-edited title off the theme', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:themeTest}'] }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'fail', label: 'fail' },
    { path: `${R}.results.0.message`, includes: 'WBP_Menu.Title', label: 'on the title' },
  ] },
  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:themeTest}' }, expected: 'success' },
  { scenario: 'AUDIT: the hand edits fail it', toolName: 'manage_blueprint', arguments: { action: 'audit_ui_theme', themePath: THEME, widgetPaths: [MENU], resolutions: ['1920x1080'] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
    { path: `${R}.rules.conformance.failed`, equals: 3, label: 'off the type scale, off the text colours, off the spacing scale' },
    { path: `${R}.rules.contrast.failed`, gte: 1, label: 'dark grey on the dark surface' },
    ruleClean(R, 'theme'),
  ] },
  // A screen drawn by art: a button and a panel whose looks are materials keep them (a tint would multiply the art),
  // the navy ink label on the art button stays dark (OnPrimary, not the blue-green Accent its tint is nearest), a
  // clear layout border stays clear, a glass panel keeps its opacity in Surface. A dark tab button is styled as the
  // quiet Secondary family with a Text label, a clear hit area is left as it is, and dark ink over a picture (earlier
  // in an Overlay, or under it in the canvas) stays dark as on art.
  { scenario: 'Setup: a screen drawn by art', toolName: 'manage_blueprint', arguments: { action: 'create_widget_blueprint', widgetPath: ART }, expected: 'success' },
  { scenario: 'Setup: its art button, art panel, layout border and glass panel', toolName: 'manage_blueprint', arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: ART, tree: {
    type: 'VerticalBox', name: 'ArtStack', slot: { anchors: [0.5, 0.5, 0.5, 0.5], alignment: [0.5, 0.5], autoSize: true }, children: [
      { type: 'Button', name: 'ArtButton', material: LOOK, children: [{ type: 'TextBlock', name: 'ArtLabel', text: 'BUY', fontSize: 24, color: [0.03, 0.03, 0.1, 1] }] },
      { type: 'Border', name: 'ArtPanel', material: LOOK, padding: [8, 8, 8, 8], children: [{ type: 'TextBlock', name: 'ArtNote', text: 'New outfit', fontSize: 18, color: [1, 1, 1, 1] }] },
      { type: 'Border', name: 'Spacer', color: [0, 0, 0, 0], padding: [8, 8, 8, 8], children: [{ type: 'TextBlock', name: 'SpacerNote', text: 'Season two', fontSize: 18, color: [0.9, 0.9, 0.9, 1] }] },
      { type: 'Border', name: 'Glass', color: [0.2, 0.2, 0.25, 0.5], padding: [8, 8, 8, 8], children: [{ type: 'TextBlock', name: 'GlassNote', text: 'Ranked', fontSize: 18, color: [0.9, 0.9, 0.9, 1] }] },
      { type: 'Button', name: 'TabButton', color: [0.03, 0.03, 0.05, 1], children: [{ type: 'TextBlock', name: 'TabLabel', text: 'HEROES', fontSize: 18, color: [0.6, 0.6, 0.65, 1] }] },
      { type: 'Button', name: 'HitArea', color: [1, 1, 1, 0], children: [{ type: 'TextBlock', name: 'HitLabel', text: 'Skip', fontSize: 18, color: [0.8, 0.8, 0.8, 1] }] },
      { type: 'Overlay', name: 'Card', children: [
        { type: 'Image', name: 'CardArt', material: LOOK },
        { type: 'TextBlock', name: 'CardName', text: 'Storm Titan', fontSize: 24, color: [0.05, 0.05, 0.08, 1] },
      ] },
    ] } }, expected: 'success' },
  { scenario: 'Setup: a banner picture on the canvas', toolName: 'manage_blueprint', arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: ART, tree: {
    type: 'Image', name: 'BannerArt', material: LOOK, slot: { anchors: [0, 0, 0, 0], position: [40, 40], size: [320, 90] } } }, expected: 'success' },
  { scenario: 'Setup: dark ink over the banner', toolName: 'manage_blueprint', arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: ART, tree: {
    type: 'TextBlock', name: 'BannerName', text: 'SEASON TWO', fontSize: 24, color: [0.05, 0.05, 0.08, 1], slot: { anchors: [0, 0, 0, 0], position: [60, 60], size: [240, 50] } } }, expected: 'success' },
  // Type in a box of its own: a 40 pt line in a 65-high canvas box would grow to the 44 pt step and overflow it, so it
  // takes 35; so does one in a 66-high pill (a Border) and one in an 82-high button whose own padding leaves it 66; the
  // same line in a box sized to it grows to 44.
  { scenario: 'Setup: a line in a box of its own', toolName: 'manage_blueprint', arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: ART, tree: {
    type: 'TextBlock', name: 'BoxedNote', text: 'Season', fontSize: 40, color: [0.9, 0.9, 0.9, 1], slot: { anchors: [0, 0, 0, 0], position: [40, 400], size: [600, 65] } } }, expected: 'success' },
  { scenario: 'Setup: a line in a pill', toolName: 'manage_blueprint', arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: ART, tree: {
    type: 'Border', name: 'Pill', color: [0.2, 0.2, 0.3, 1], padding: [8, 0, 8, 0], slot: { anchors: [0, 0, 0, 0], position: [40, 600], size: [300, 66] },
    children: [{ type: 'TextBlock', name: 'PillPrice', text: '1200', fontSize: 40, color: [0.9, 0.9, 0.9, 1] }] } }, expected: 'success' },
  { scenario: 'Setup: a label in a button', toolName: 'manage_blueprint', arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: ART, tree: {
    type: 'Button', name: 'Apply', color: [0.9, 0.35, 0.2, 1], padding: [16, 8, 16, 8], slot: { anchors: [0, 0, 0, 0], position: [400, 600], size: [300, 82] },
    children: [{ type: 'TextBlock', name: 'ApplyLabel', text: 'APPLY', fontSize: 40, color: [0.03, 0.03, 0.1, 1], slot: { hAlign: 'center', vAlign: 'center' } }] } }, expected: 'success' },
  { scenario: 'Setup: a line sized to its text', toolName: 'manage_blueprint', arguments: { action: 'add_panel_widget', widgetKind: 'widget_tree', widgetPath: ART, tree: {
    type: 'TextBlock', name: 'FreeNote', text: 'Season', fontSize: 40, color: [0.9, 0.9, 0.9, 1], slot: { anchors: [0, 0, 0, 0], position: [40, 500], autoSize: true } } }, expected: 'success' },
  // A theme written before the Secondary roles existed: they are solved from its own colours and written back.
  { scenario: 'Setup: the theme without its Secondary roles', toolName: 'manage_blueprint', arguments: { action: 'remove_variable', blueprintPath: THEME, variableNames: ['ThemeSecondary', 'ThemeSecondaryHover', 'ThemeSecondaryPressed'] }, expected: 'success' },
  { scenario: 'COMPILE: the theme keeps the art', toolName: 'manage_blueprint', arguments: { action: 'compile_ui_theme', themePath: THEME, widgetPaths: [ART] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.reused`, equals: true, label: 'the dark theme reused' },
    { path: `${R}.theme.colors.Secondary`, exists: true, label: 'the missing Secondary roles solved' },
    { path: `${R}.widgets.0.keptArt`, equals: 2, label: 'the art button and the art panel keep their art' },
    { path: `${R}.widgets.0.buttons`, equals: 2, label: 'the tab and the apply button are tinted: the art button and the clear hit area are not' },
    { path: `${R}.widgets.0.secondaryButtons`, equals: 1, label: 'the dark tab is a Secondary button' },
    { path: `${R}.widgets.0.textsHeldInBox`, equals: 3, label: 'the boxed line, the pill price and the button label are held to their room' },
    { path: `${R}.widgets.0.borders`, equals: 2, label: 'the glass panel and the pill take Surface: the layout border stays clear' },
    ruleClean(`${R}.proof`, 'conformance'), ruleClean(`${R}.proof`, 'contrast'),
  ] },
  { scenario: 'VERIFY: the glass panel kept its opacity', toolName: 'inspect', arguments: { action: 'get_property', objectPath: `${ART}.WBP_Art:WidgetTree.Glass`, propertyName: 'BrushColor.A' }, expected: 'success', assertions: [
    { path: `${R}.value`, approximately: 0.5, tolerance: 0.01, label: 'glass at its own opacity' },
  ] },
  { scenario: 'VERIFY: the art button kept its untinted look', toolName: 'inspect', arguments: { action: 'get_property', objectPath: `${ART}.WBP_Art:WidgetTree.ArtButton`, propertyName: 'WidgetStyle.Normal.TintColor.SpecifiedColor.G' }, expected: 'success', assertions: [
    { path: `${R}.value`, approximately: 1, tolerance: 0.001, label: 'white: the material draws as made' },
  ] },
  { scenario: 'VERIFY: the dark label on the art button stayed dark', toolName: 'inspect', arguments: { action: 'get_property', objectPath: `${ART}.WBP_Art:WidgetTree.ArtLabel`, propertyName: 'ColorAndOpacity.SpecifiedColor.R' }, expected: 'success', assertions: [
    { path: `${R}.value`, lte: 0.1, label: 'OnPrimary, dark' },
  ] },
  { scenario: 'VERIFY: the solved Secondary roles were written back', toolName: 'inspect', arguments: { action: 'get_property', objectPath: `${THEME}.Default__BP_UITheme_C`, propertyName: 'ThemeSecondary.R' }, expected: 'success', assertions: [
    { path: `${R}.value`, lte: 0.1, label: 'a dark Secondary on the theme Blueprint' },
  ] },
  { scenario: 'VERIFY: the boxed line took the step below', toolName: 'inspect', arguments: { action: 'get_property', objectPath: `${ART}.WBP_Art:WidgetTree.BoxedNote`, propertyName: 'Font.Size' }, expected: 'success', assertions: [
    { path: `${R}.value`, equals: 35, label: '35, not 44: it stays in its box' },
  ] },
  { scenario: 'VERIFY: the pill price took the step below', toolName: 'inspect', arguments: { action: 'get_property', objectPath: `${ART}.WBP_Art:WidgetTree.PillPrice`, propertyName: 'Font.Size' }, expected: 'success', assertions: [
    { path: `${R}.value`, equals: 35, label: '35, not 44: it stays in its pill' },
  ] },
  { scenario: 'VERIFY: the button label took the step below', toolName: 'inspect', arguments: { action: 'get_property', objectPath: `${ART}.WBP_Art:WidgetTree.ApplyLabel`, propertyName: 'Font.Size' }, expected: 'success', assertions: [
    { path: `${R}.value`, equals: 35, label: '35, not 44: it stays inside the button and its padding' },
  ] },
  { scenario: 'VERIFY: the free line took the nearest step', toolName: 'inspect', arguments: { action: 'get_property', objectPath: `${ART}.WBP_Art:WidgetTree.FreeNote`, propertyName: 'Font.Size' }, expected: 'success', assertions: [
    { path: `${R}.value`, equals: 44, label: '44, the nearest step' },
  ] },
  { scenario: 'VERIFY: the tab took the quiet Secondary colour', toolName: 'inspect', arguments: { action: 'get_property', objectPath: `${ART}.WBP_Art:WidgetTree.TabButton`, propertyName: 'WidgetStyle.Normal.TintColor.SpecifiedColor.R' }, expected: 'success', assertions: [
    { path: `${R}.value`, lte: 0.1, label: 'dark, not the bright Primary' },
  ] },
  { scenario: 'VERIFY: the tab label is Text', toolName: 'inspect', arguments: { action: 'get_property', objectPath: `${ART}.WBP_Art:WidgetTree.TabLabel`, propertyName: 'ColorAndOpacity.SpecifiedColor.R' }, expected: 'success', assertions: [
    { path: `${R}.value`, gte: 0.7, label: 'light text on the dark tab' },
  ] },
  { scenario: 'VERIFY: the clear hit area stayed clear', toolName: 'inspect', arguments: { action: 'get_property', objectPath: `${ART}.WBP_Art:WidgetTree.HitArea`, propertyName: 'BackgroundColor.A' }, expected: 'success', assertions: [
    { path: `${R}.value`, equals: 0, label: 'still draws nothing' },
  ] },
  { scenario: 'VERIFY: ink over the picture in the overlay stayed dark', toolName: 'inspect', arguments: { action: 'get_property', objectPath: `${ART}.WBP_Art:WidgetTree.CardName`, propertyName: 'ColorAndOpacity.SpecifiedColor.R' }, expected: 'success', assertions: [
    { path: `${R}.value`, lte: 0.1, label: 'OnPrimary, dark: read as on art, not on the page' },
  ] },
  { scenario: 'VERIFY: ink over the banner on the canvas stayed dark', toolName: 'inspect', arguments: { action: 'get_property', objectPath: `${ART}.WBP_Art:WidgetTree.BannerName`, propertyName: 'ColorAndOpacity.SpecifiedColor.R' }, expected: 'success', assertions: [
    { path: `${R}.value`, lte: 0.1, label: 'OnPrimary, dark: read as on art, not on the page' },
  ] },
  { scenario: 'ERROR: no text holds 7:1 on a mid-grey page', toolName: 'manage_blueprint', arguments: { action: 'compile_ui_theme', themePath: `${DIR}/BP_Grey`, backgroundColor: '#777777', minContrast: 7 }, expected: 'error|THEME_IMPOSSIBLE' },
  { scenario: 'ERROR: a colour that is no #RRGGBB', toolName: 'manage_blueprint', arguments: { action: 'compile_ui_theme', themePath: `${DIR}/BP_Bad`, primaryColor: 'blue' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a widget that is not there', toolName: 'manage_blueprint', arguments: { action: 'compile_ui_theme', themePath: `${DIR}/BP_Bad`, widgetPaths: [`${DIR}/WBP_None`] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a Blueprint that holds no theme', toolName: 'manage_blueprint', arguments: { action: 'audit_ui_theme', themePath: MENU }, expected: 'error|NOT_COMPILED' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success' },
];

runToolTests('compile-ui-theme', testCases);
