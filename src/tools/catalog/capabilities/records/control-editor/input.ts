/**
 * Input simulation record: simulate_input.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { ANY_EDITOR_STATE, buildCoreRecord } from '../core/builder.js';
import { P } from './properties.js';

const F = 'input';
const D = 'editor';

export const INPUT_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'control_editor', action: 'simulate_input', domain: D, family: F,
    editorStates: ANY_EDITOR_STATE,
    // The widget verbs are not in the action name, and topics cannot outrank a
    // widget-authoring record that carries them: "click widget button" landed on
    // add_content_widget, which edits a Widget Blueprint instead of pressing one.
    // widget_click is the type value itself: "widget click" ranked bind_widget first.
    aliases: ['control_editor.click_widget', 'control_editor.widget_click', 'control_editor.press_ui_button'],
    topics: ['click button', 'click ui button', 'click button in running game', 'check or toggle a checkbox in running game', 'press key', 'press jump key', 'make the player jump', 'simulate key press', 'drive game ui', 'test running game', 'list live widgets', 'list widgets in running game', 'widgets on screen', 'list buttons on screen', 'press space', 'press spacebar', 'hold key down', 'walk the player forward', 'list open widgets in game'],
    summary: 'Simulate a keyboard or mouse input event (key_down, key_up, key_tap, mouse_click, mouse_move), or list and press the live UMG widgets of a PIE session (widget_list, widget_click).',
    whenToUse: [
      'Synthetic input must be injected into the editor or PIE.',
      'A game has to be played: key_tap taps a key, key_down with holdSeconds holds it for that many game seconds, and inputAction injects an Enhanced Input action directly when no key is mapped to it.',
      'A game UI must be operated in PIE: widget_list names every live widget, and widget_click presses a Button, toggles a CheckBox, sets a Slider (value) or types into a text field (typedText) by name without touching the OS cursor, so it works while the editor window is in the background.',
    ],
    whenNotToUse: ['Real hardware input is available.'],
    inputProps: {
      key: P.key,
      type: P.type,
      inputType: P.inputType,
      inputAction: P.inputAction,
      value: P.value,
      holdSeconds: P.holdSeconds,
      x: P.x,
      y: P.y,
      z: P.z,
      button: P.button,
      widget: P.widget,
      typedText: P.typedText,
    },
    required: [],
    // The handler already computes all three of these
    // (Private/Domains/ControlEditor/McpEditorInput.cpp),
    // but the record declared no outputs at all, so the gateway stripped them and
    // left only "delivered to PIE" -- which means ROUTED, not consumed. An
    // Enhanced Input game silently ignores a raw Slate key, and with these fields
    // dropped the call looked like an unqualified success while the pawn never
    // moved. handledByPIE is the field that distinguishes the two.
    outputProps: {
      routedToPIE: { type: 'boolean', description: 'The event was routed to the PIE viewport rather than the editor.' },
      handledByPIE: { type: 'boolean', description: 'The game\'s own input took it. False with routedToPIE true: a game widget took it when handledBySlate is true (the one holding keyboard focus, which message names); else nothing bound the key, no active input mapping context maps it (inject the action with inputAction instead).' },
      handledBySlate: { type: 'boolean', description: 'A widget took it: the game\'s own when routedToPIE is true, else one of the editor\'s.' },
      injectedAction: { type: 'string', description: 'The Enhanced Input action that was injected, when inputAction resolved to one. Absent means the call went down the raw-key path, which reaches the game only through a mapping context that maps the key.' },
      widgets: {
        type: 'array',
        items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true },
        description: 'widget_list: each live user widget (userWidget, object, inViewport) with its Button/CheckBox/Slider/text field children (name, type, enabled, visible (it and every panel holding it), focused, and text, value or checked), texts (what its other visible text blocks read, at most 20) and, for one made at runtime and added to another widget\'s panel such as a list row, in (Owner.Panel), or for one a widget component shows (a health bar, a menu on the screen or on a surface), in (Actor.Component (on screen) or (in the world)).',
      },
      widget: { type: 'string', description: 'widget_click: the widget that was driven, as Owner.Name.' },
      widgetType: { type: 'string', description: 'widget_click: the driven widget\'s class (Button, CheckBox, Slider, EditableTextBox ...).' },
      pawn: { type: 'string', description: 'In PIE, the pawn the player controls, by the name actor calls take: read it (control_actor get_transform) once a hold is over to see what the input did.' },
    },
    effect: 'write',
   
    exampleInput: { action: 'simulate_input', type: 'key_down', key: 'SpaceBar' },
    exampleOutput: { success: true, message: 'Input simulated', routedToPIE: true, handledByPIE: true, handledBySlate: false },
  }),
];
