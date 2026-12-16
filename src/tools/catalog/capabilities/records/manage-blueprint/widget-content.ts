/**
 * Widget content widget records (12): add_text_block, add_rich_text_block,
 * add_image, add_button, add_check_box, add_slider, add_progress_bar,
 * add_text_input, add_combo_box, add_spin_box, add_list_view, add_tree_view.
 *
 * Each adds a UMG content widget to a Widget Blueprint's WidgetTree. The
 * widget handle returned is `slotName`. Required: widgetPath.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildRecord, WIDGET_PLUGINS } from './helpers.js';
import { P } from './properties.js';

const FAMILY = 'widget-content';
const DOMAIN = 'widget';
const SLOT_OUT = { slotName: P.slotName, index: { type: 'integer', description: 'Where it sits among the children of its parent, 0 first.' } };

// A list with no entry class leaves its Widget Blueprint unable to compile, so the class is required.
const LIST_ENTRY = { type: 'string', description: 'The Widget Blueprint (/Game/UI/WBP_Row) or UserWidget class each entry is drawn with.' };
const LIST_ENTRY_NOTE = 'A Widget Blueprint that is not yet a list entry is given the User Object List Entry interface, compiled and saved (entryInterfaceAdded, entryBlueprintSaved); a native class without it, or a path that loads no widget class, is refused and nothing is added.';

const LIST_OUT = {
  entryInterfaceAdded: { type: 'boolean', description: 'The entry Widget Blueprint was given User Object List Entry by this call.' },
  entryBlueprintSaved: { type: 'boolean', description: 'With entryInterfaceAdded: the entry Widget Blueprint was saved with it.' },
};

function content(action: string, id: string, summary: string, extraProps: Record<string, unknown> = {}, extraRequired: readonly string[] = []): CapabilityRecordSource {
  return buildRecord({
    id,
    action,
    family: FAMILY,
    domain: DOMAIN,
    summary,
    whenToUse: [`A new ${action.replace(/^add_/, '').replace(/_/g, ' ')} widget must be added to a Widget Blueprint.`],
    whenNotToUse: ['A panel container is needed instead (see widget-panels family).'],
    inputProps: { widgetPath: P.widgetPath, slotName: P.slotName, parentSlot: P.parentSlot, index: P.childIndex, positionX: P.positionX, positionY: P.positionY, sizeX: P.sizeX, sizeY: P.sizeY, ...extraProps },
    required: ['widgetPath', ...extraRequired],
    outputProps: 'entryWidgetClass' in extraProps ? { ...SLOT_OUT, ...LIST_OUT } : SLOT_OUT,
    outputRequired: ['slotName'],
    effect: 'write',
    latency: 'interactive',
    resources: 'low',
    plugins: WIDGET_PLUGINS,
    exampleInput: {
      action, widgetPath: '/Game/UI/WBP_MainUI', slotName: action.replace(/_/g, ' ').replace('add ', 'Widget_'),
      ...('entryWidgetClass' in extraProps ? { entryWidgetClass: '/Game/UI/WBP_Row' } : {}),
    },
    exampleOutput: { success: true, slotName: action.replace(/_/g, ' ').replace('add ', 'Widget_') },
  });
}

export const WIDGET_CONTENT_RECORDS: readonly CapabilityRecordSource[] = [
  content('add_text_block', 'blueprint.add_text_block', 'Add a Text Block widget for displaying read-only text.', { text: P.text, fontSize: P.fontSize, colorAndOpacity: P.colorAndOpacity, autoWrap: P.autoWrap, isEnabled: P.isEnabled }),
  content('add_rich_text_block', 'blueprint.add_rich_text_block', 'Add a Rich Text Block widget for styled/markup text.', { text: P.text, fontSize: P.fontSize, isEnabled: P.isEnabled }),
  content('add_image', 'blueprint.add_image', 'Add an Image widget for displaying a texture or brush.', { texturePath: P.texturePath, brushSize: P.brushSize, colorAndOpacity: P.colorAndOpacity, isEnabled: P.isEnabled }),
  content('add_button', 'blueprint.add_button', 'Add a Button widget for click interaction.', { text: { type: 'string', description: 'Label: a dark text block <slotName>_Text inside the button.' }, isEnabled: P.isEnabled, colorAndOpacity: P.colorAndOpacity }),
  content('add_check_box', 'blueprint.add_check_box', 'Add a Check Box widget for boolean toggle.', { isChecked: P.isChecked, isEnabled: P.isEnabled }),
  content('add_slider', 'blueprint.add_slider', 'Add a Slider widget for range selection.', { minValue: P.minValue, maxValue: P.maxValue, stepSize: P.stepSize, isEnabled: P.isEnabled, value: P.value }),
  content('add_progress_bar', 'blueprint.add_progress_bar', 'Add a Progress Bar widget for percentage display.', { percent: P.percent, fillColorAndOpacity: P.fillColorAndOpacity, isMarquee: P.isMarquee, isEnabled: P.isEnabled }),
  content('add_text_input', 'blueprint.add_text_input', 'Add a Text Input (editable text) widget for user text entry.', { inputType: P.inputType, hintText: P.hintText, isEnabled: P.isEnabled }),
  content('add_combo_box', 'blueprint.add_combo_box', 'Add a Combo Box (dropdown) widget for option selection.', { options: P.options, selectedOption: P.selectedOption, isEnabled: P.isEnabled }),
  content('add_spin_box', 'blueprint.add_spin_box', 'Add a Spin Box widget for numeric increment/decrement.', { minValue: P.minValue, maxValue: P.maxValue, delta: P.delta, value: P.value, isEnabled: P.isEnabled }),
  content('add_list_view', 'blueprint.add_list_view', `Add a List View widget for scrollable entry lists, each entry drawn with entryWidgetClass. ${LIST_ENTRY_NOTE}`, { orientation: P.orientation, isEnabled: P.isEnabled, entryWidgetClass: LIST_ENTRY }, ['entryWidgetClass']),
  content('add_tree_view', 'blueprint.add_tree_view', `Add a Tree View widget for hierarchical entry display, each entry drawn with entryWidgetClass. ${LIST_ENTRY_NOTE}`, { orientation: P.orientation, isEnabled: P.isEnabled, entryWidgetClass: LIST_ENTRY }, ['entryWidgetClass']),
  buildRecord({
    id: 'blueprint.add_widget_component',
    action: 'add_widget_component',
    family: FAMILY,
    domain: DOMAIN,
    summary: 'Add a widget of any UMG class to a Widget Blueprint by class name.',
    whenToUse: ['A widget class is needed that no dedicated add_* action covers.'],
    whenNotToUse: ['A dedicated action exists for the class (prefer add_button, add_text_block, and the rest).'],
    inputProps: {
      widgetPath: P.widgetPath,
      componentType: P.componentType,
      slotName: P.slotName,
      parentSlot: P.parentSlot,
      positionX: P.positionX,
      positionY: P.positionY,
      sizeX: P.sizeX,
      sizeY: P.sizeY,
      text: P.text,
      entryWidgetClass: { ...LIST_ENTRY, description: `For a ListView, TileView or TreeView (required for them): ${LIST_ENTRY.description} ${LIST_ENTRY_NOTE}` },
    },
    required: ['widgetPath', 'componentType'],
    outputProps: {
      widgetPath: P.widgetPath,
      componentName: P.componentName,
      componentType: { type: 'string', description: 'Resolved widget class name, which may differ from the requested componentType.' },
      parentName: P.parentName,
      ...LIST_OUT,
    },
    outputRequired: ['widgetPath', 'componentName', 'componentType', 'parentName'],
    effect: 'write',
    latency: 'interactive',
    resources: 'low',
    plugins: WIDGET_PLUGINS,
    exampleInput: { action: 'add_widget_component', widgetPath: '/Game/UI/WBP_MainUI', componentType: 'TextBlock', slotName: 'Caption', text: 'Ready' },
    exampleOutput: { success: true, widgetPath: '/Game/UI/WBP_MainUI', componentName: 'Caption', componentType: 'TextBlock', parentName: 'CanvasPanel_0' },
  }),
  buildRecord({
    id: 'blueprint.set_font',
    action: 'set_font',
    family: FAMILY,
    domain: DOMAIN,
    summary: 'Set the font asset and size on a Text Block or Rich Text Block inside a Widget Blueprint.',
    whenToUse: ['A text widget needs a specific font face or size.'],
    whenNotToUse: ['The target is not a text widget (UNSUPPORTED_WIDGET).'],
    inputProps: { widgetPath: P.widgetPath, slotName: P.slotName, font: P.font, fontSize: P.fontSize },
    required: ['widgetPath', 'slotName'],
    outputProps: { widgetPath: P.widgetPath, slotName: P.slotName, fontSize: P.fontSize, saved: { type: 'boolean', description: 'Whether the Widget Blueprint was saved after the change.' } },
    outputRequired: ['widgetPath', 'slotName', 'fontSize'],
    effect: 'write',
    latency: 'interactive',
    resources: 'low',
    plugins: WIDGET_PLUGINS,
    exampleInput: { action: 'set_font', widgetPath: '/Game/UI/WBP_MainUI', slotName: 'TitleText', fontSize: 32 },
    exampleOutput: { success: true, widgetPath: '/Game/UI/WBP_MainUI', slotName: 'TitleText', fontSize: 32 },
  }),
  buildRecord({
    id: 'blueprint.set_margin',
    action: 'set_margin',
    family: FAMILY,
    domain: DOMAIN,
    summary: 'Set the margin on a widget: the padding of its parent slot, for every slot that carries one (Horizontal Box, Vertical Box, Overlay, Border, Scroll Box, Size Box, Scale Box, Uniform Grid and more), and a Border widget\'s own content padding. A side left out is 0.',
    whenToUse: ['A widget needs spacing applied through its parent slot.'],
    whenNotToUse: ['The parent slot carries no margin, as a Canvas Panel slot (INVALID_SLOT): position it with set_widget_layout instead.'],
    inputProps: { widgetPath: P.widgetPath, slotName: P.slotName, left: P.left, top: P.top, right: P.right, bottom: P.bottom },
    required: ['widgetPath', 'slotName'],
    outputProps: { widgetPath: P.widgetPath, slotName: P.slotName, left: P.left, top: P.top, right: P.right, bottom: P.bottom, saved: { type: 'boolean', description: 'Whether the Widget Blueprint was saved after the change.' } },
    outputRequired: ['widgetPath', 'slotName', 'left', 'top', 'right', 'bottom'],
    effect: 'write',
    latency: 'interactive',
    resources: 'low',
    plugins: WIDGET_PLUGINS,
    exampleInput: { action: 'set_margin', widgetPath: '/Game/UI/WBP_MainUI', slotName: 'TitleText', left: 8, top: 8, right: 8, bottom: 8 },
    exampleOutput: { success: true, widgetPath: '/Game/UI/WBP_MainUI', slotName: 'TitleText', left: 8, top: 8, right: 8, bottom: 8 },
  }),
];
