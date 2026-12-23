/**
 * Shared JSON-Schema property fragments for manage_blueprint records.
 *
 * Every property mirrors a field declared in
 * src/tools/definitions/core/blueprint/manage-blueprint-{core,widget}-properties.ts
 * so the canonical input schema and the capability record schemas agree.
 *
 * Reflection-boundary markers (`x-unreal-reflection-boundary: true`) are applied
 * to unbounded object/array inputs that cross into Unreal reflection (metadata,
 * properties, operations, parameters) per the shared json-schema validator.
 */
import type { JsonObject } from '../../model.js';
import { proseStr } from '../shared/schema-props.js';

const S = (d: string): JsonObject => ({ type: 'string', description: d });
const N = (d: string): JsonObject => ({ type: 'number', description: d });
const B = (d: string): JsonObject => ({ type: 'boolean', description: d });

export const P = {
  // Common
  // Blueprint paths and names
  blueprintPath: S('Canonical /Game Blueprint asset path.'),
  savePath: S('Destination /Game folder for a new Blueprint.'),
  name: S('Name for the new Blueprint or asset.'),
  newName: S('New name for a renamed variable, function, or component.'),
  parentClass: S('Parent class path for Blueprint creation (e.g. /Script/Engine.Actor).'),
  blueprintType: S('Picks the parent class when parentClass is absent: Actor, Pawn, Character or FunctionLibrary; Interface makes a Blueprint Interface (its functions with add_function, taken on with implement_interface).'),
  // SCS / components
  componentType: S('Component class name to add.'),
  componentClass: S('Component class path for SCS node creation.'),
  componentName: S('Name for the SCS component node.'),
  parentComponent: S('Parent component to put the component under: one of this Blueprint\'s own, a parent Blueprint\'s scene component, or a native one (Mesh, CapsuleComponent).'),
  attachTo: S('Socket or parent component to attach to: one of this Blueprint\'s own, a parent Blueprint\'s part, or a native one (Mesh, CapsuleComponent).'),
  location: { type: 'object', description: 'Relative location {x, y, z} for an SCS component template.', additionalProperties: true, 'x-unreal-reflection-boundary': true },
  rotation: { type: 'object', description: 'Relative rotation {pitch, yaw, roll} for an SCS component template.', additionalProperties: true, 'x-unreal-reflection-boundary': true },
  scale: { type: 'object', description: 'Relative scale {x, y, z} for an SCS component template, or {x, y} for a widget render transform.', additionalProperties: true, 'x-unreal-reflection-boundary': true },
  newParent: S('The panel widget to move the widget under, by its name in the tree.'),
  meshPath: S('Static/Skeletal mesh asset path for a mesh component.'),
  materialPath: S('Material asset path for a component.'),
  applyAndSave: B('Whether to save the Blueprint after applying SCS changes.'),
  // Variables
  variableName: S('Variable name to add, remove, rename, or modify.'),
  variableType: S('Variable type, any case. Basic: Boolean, Byte, Integer, Int64, Float, Double, String, Name, Text, Vector, Vector2D, Vector4, Rotator, Transform, Color, LinearColor. References: Object or Class (any UObject), or Object:<class>, Class:<class>, SoftObject:<class>, SoftClass:<class> with a class name or path (Actor, /Script/UMG.Widget, /Game/Blueprints/BP_Door); a bare class name or path is an object reference to that class. Structs: struct:<path> (struct:/Game/Data/F_Item), a /Script path (/Script/Engine.HitResult) or a struct name (HitResult). Enums: enum:<object path> (enum:/Script/Engine.ECollisionChannel, enum:/Game/Enums/E_State.E_State). Containers: Array<T>, Set<T> or Map<Key,Value> (also Array:T, Set:T, Map:Key,Value); a map key is Byte, Integer, Int64, Name, String or an enum. Example: Array<Object:/Script/UMG.Widget>. An unknown spelling is refused with TYPE_RESOLUTION_FAILED and the reason.'),
  defaultValue: { description: 'Default value for the variable, in the form get_property reads back: a number, string or bool, {"x": 0, "y": 0, "z": 100} for a Vector, an array for an Array or Set, and a JSON object of key: value for a Map ({"Apple": 3}). A value its type cannot take is refused with DEFAULT_NOT_APPLIED and the variable is not added.' },
  oldName: S('Current variable name before renaming.'),
  category: S('Category folder for the variable.'),
  isReplicated: B('Whether the variable is replicated.'),
  isPublic: B('Instance Editable (the editor\'s eye toggle): true, the default when left out, shows the variable on placed instances in the Details panel; false keeps it to the Blueprint itself.'),
  instanceEditable: B('Instance Editable by the editor\'s own name (the key add_behaviour recipes use): the same flag as isPublic. Given with isPublic, both must agree (INVALID_ARGUMENT otherwise).'),
  // Metadata
  propertyName: S('Property name to set on the CDO or component.'),
  propertyValue: { description: 'Value to assign to the property. An object or class reference takes a path (a Blueprint class path ends in _C); null or "None" clears it.' },
  metadata: {
    type: 'object',
    description: 'Arbitrary metadata key-value pairs.',
    additionalProperties: true,
    'x-unreal-reflection-boundary': true,
  },
  properties: {
    type: 'object',
    description: 'Property bag applied to the CDO, component template, or node: name to value. A dotted name reaches a member of a component or struct (CapsuleComponent.CapsuleRadius, BodyInstance.CollisionEnabled); on a Blueprint\'s class defaults a native component also answers to its object name (CollisionCylinder.CapsuleRadius, CharMoveComp.MaxWalkSpeed). An object or class reference takes a path (a Blueprint class path ends in _C); null or "None" clears it.',
    additionalProperties: true,
    'x-unreal-reflection-boundary': true,
  },
  // Graph
  graphName: S('The graph: EventGraph, UserConstructionScript or a function\'s name. Omitted: the graph that holds the node the call names by its id, else EventGraph.'),
  nodeType: S('The node to create: CallFunction (memberName, plus memberClass for a function of another class), Event (eventName: BeginPlay, Tick), CustomEvent (customEventName), VariableGet or VariableSet (memberName), Cast (targetClass), InputAxisEvent (inputAxisName), Branch, Sequence, Select, Switch, SwitchOnInt, SwitchOnEnum (enumPath: one exec output per value, named after it), SwitchOnString, DoOnce, DoN, FlipFlop, Gate, MultiGate, ForLoop, ForEachLoop, WhileLoop (each also WithBreak), MakeArray, GetArrayItem (an array\'s Get: pins Array, Dimension 1 for the index, Output), MakeStruct and BreakStruct (structPath), SpawnActorFromClass, GetAllActorsOfClass, Self, CallDelegate (memberName: an event dispatcher, memberClass: another class\'s), BindEvent (the same, plus eventName: a Bind Event node and a custom event with the dispatcher\'s inputs wired to it, eventNodeGuid in the reply), CreateDelegate (a Create Event node to wire from its OutputDelegate pin into a delegate input: memberName a function or custom event of this Blueprint, or memberClass, memberName and pinName a function\'s delegate parameter, which also makes a custom event with that delegate\'s inputs, eventName, eventNodeGuid in the reply), Timeline (timelineName; edit_timeline keys its tracks), Reroute, Comment, MathExpression (its formula goes in set_node_property Expression) (a Switch on Int is made with only Default: wire a case by its number, from "$id.0", "$id.1"..., and the case pin is added; a Sequence or a commutative math node grows its inputs the same way); a common function by name (PrintString, Delay, SetActorLocation, GetPlayerPawn, GetActorOfClass, IsValid, PlaySound2D; IsValid is the pure function, K2Node_IsValid the Is Valid macro with exec pins exec, InputObject, Is Valid and Is Not Valid); or a K2Node class name that inspect_graph info=node_types lists. In an Animation Blueprint\'s AnimGraph or a state\'s graph (graphName), any animation node by class: AnimGraphNode_TwoBoneIK, TwoBoneIK or Two Bone IK (info=node_types with filter IK lists them; animation_physics configure_anim_graph_node set_value sets its settings); a node the graph cannot hold is refused (NODE_NOT_ALLOWED_IN_GRAPH). For create_struct_make_break_nodes: make or break.'),
  nodeId: S('Id of an existing node: the nodeGuid edit_graph returned when it made the node, a nodeId inspect_graph lists, or the id read_graph_as_code prints (n8c1d0e). The start of a GUID, 8 digits or more, does as well.'),
  nodeName: S('Human-readable node name.'),
  memberName: S('The function, variable or event the node uses (PrintString, GetGameTimeInSeconds). A function whose name is not known: inspect_graph info functions finds it by what it does. A variable Blueprints cannot read, or for VariableSet write (not Blueprint-visible, read-only), is refused with VARIABLE_NOT_ACCESSIBLE.'),
  memberClass: S('The class that declares the function or variable (KismetMathLibrary, Character, or a Blueprint path); inspect_graph info functions names a function\'s. A component\'s property takes the component\'s class: MaxWalkSpeed is CharacterMovementComponent\'s, and a VariableGet of CharacterMovement feeds the node\'s self pin. Omitted: the Blueprint itself and, for a function, the common libraries are searched.'),
  targetClass: S(
    'Target class for a node that carries one: a Cast target, a CreateWidget or '
      + 'SpawnActor class, the subsystem a Get Subsystem node returns, or the class '
      + 'GetAllActorsOfClass and GetActorOfClass look for (their result is then typed to it, '
      + 'so a ForEach element wires to its functions). Required '
      + 'for cast and subsystem nodes, whose type is stored on the node itself and '
      + 'cannot be set afterwards.',
  ),
  pinName: S('Pin name on a graph node.'),
  linkedTo: S('Target pin descriptor for a pin link.'),
  nodeGuid: S('Node GUID accepted in place of nodeId.'),
  sourceNode: S('Source node id accepted in place of fromNodeId.'),
  targetNode: S('Target node id accepted in place of toNodeId.'),
  sourcePin: S('Source pin name on the originating node.'),
  targetPin: S('Target pin name on the destination node.'),
  inputAxisName: S('Axis name for an InputAxis event node.'),
  inputActionPath: S('Enhanced Input action asset path for an EnhancedInputAction node.'),
  inputActionAssetPath: S('Enhanced Input action asset path accepted in place of inputActionPath.'),
  actionPath: S('Enhanced Input action asset path accepted in place of inputActionPath.'),
  fromNodeId: S('Source node identifier for a pin connection.'),
  fromPinName: S('Source pin name for a pin connection.'),
  toNodeId: S('Target node identifier for a pin connection.'),
  toPinName: S('Target pin name for a pin connection.'),
  posX: N('X position of the new node in the graph (default 0, the origin). add_node and create_node move a node right past any node already where it would go, a given spot or the origin, and the reply says where it was placed; only a row with no free spot is refused (NODE_OVERLAP, with a suggestedPosition). add_event with no position puts the event below the events already there.'),
  posY: N('Y position of the new node in the graph (default 0).'),
  includePins: B('When true, graph details include per-node pins and links.'),
  structPath: S('Blueprint Struct asset path (UserDefinedStruct or native UScriptStruct).'),
  // Functions / events
  functionName: S('Function name to add or remove.'),
  nodeFunctionName: S('Function a CallFunction node calls (the same as memberName), e.g. PrintString.'),
  pure: B('Build a Cast node pure (no exec pins, as in the editor\'s Convert to pure cast); default false.'),
  eventType: S('custom (the default), or the name of a built-in event: BeginPlay, Tick, ActorBeginOverlap.'),
  eventName: S('Custom event name.'),
  customEventName: S('Custom event name to create.'),
  parameters: {
    type: 'array',
    description: 'Event parameters, each {name, type}. Types: bool, byte, int, int64, float, double, string, name, text, vector, vector2d, rotator, transform, color, linearcolor, object, class, a class, struct or enum name (Actor, HitResult), Object:/Script/Engine.Actor, Struct:<path>, Enum:<path>, and Array<T>, Set<T> or Map<Key,Value>. A nameless entry or a type no pin takes is refused (TYPE_RESOLUTION_FAILED) before anything changes.',
    items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true },
    'x-unreal-reflection-boundary': true,
  },
  inputs: {
    type: 'array',
    description: 'Function inputs, each {name, type}, with the types add_event parameters take (Float, Vector, Actor, Array<Int> ...). A nameless entry or a type no pin takes is refused (TYPE_RESOLUTION_FAILED) before anything changes.',
    items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true },
    'x-unreal-reflection-boundary': true,
  },
  outputs: {
    type: 'array',
    description: 'Function outputs (its return values), each {name, type}, with the types inputs take.',
    items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true },
    'x-unreal-reflection-boundary': true,
  },
  localVariables: {
    type: 'array',
    description: 'The function\'s local variables, each {name, type, defaultValue}, with the types inputs take. VariableGet and VariableSet nodes made in the function find them by name. A const override (an EQS context\'s ProvideLocationsSet) builds an array only in a local.',
    items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true },
    'x-unreal-reflection-boundary': true,
  },
  // Compilation
  saveAfterCompile: B('Whether to save the asset after compiling.'),
  // Probe / handle
  operations: {
    type: 'array',
    description: 'Batch operations for probe_handle.',
    items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true },
    'x-unreal-reflection-boundary': true,
  },
  // Widget paths
  path: S('Destination /Game folder for a new Widget Blueprint.'),
  widgetPath: S('Canonical /Game Widget Blueprint asset path.'),
  folder: S('Destination /Game folder for a Widget Blueprint.'),
  slotName: S('Slot name for a child widget inside its parent.'),
  parentSlot: S('Parent slot to add the widget to.'),
  childIndex: { type: 'integer', minimum: 0, description: 'Where it goes among the children of its parent, 0 first (a box lays them out in that order); left out, it goes last.' },
  // Widget layout
  anchorMin: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Minimum anchor point (0-1).' },
  anchorMax: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Maximum anchor point (0-1).' },
  alignment: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'CanvasPanel child: the pivot {x, y}, each 0-1. Any other slot (box, overlay, border, scroll box): x is the horizontal and y the vertical alignment, each a number (0 left/top, 0.5 center, 1 right/bottom) or a word: "fill", "left", "center", "right", "top", "bottom"; leave one out to keep it. {"x": "fill", "y": "center"} spans the width and centers vertically.' },
  zOrder: N('Z-order for a canvas slot.'),
  padding: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Widget slot padding {left,top,right,bottom}.' },
  position: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Widget position offset.' },
  // set_size reads this via GetObjectField + x/y, exactly like position/alignment;
  // it was declared as a bare number, which no handler ever read.
  size: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Size override {x,y} of a CanvasPanel child. A HorizontalBox, VerticalBox or ScrollBox child is sized by sizeRule and fillValue instead.' },
  sizeRule: S('A HorizontalBox, VerticalBox or ScrollBox child: Auto sizes it to its content, Fill shares the free space between the Fill children by their fillValue weights (case-insensitive). Two buttons in a row that should share it evenly are both Fill with the same fillValue; a ScrollBox child that is Fill spans the box when it is shorter, so a vertical alignment of center can center it.'),
  fillValue: { type: 'number', minimum: 0, description: 'A HorizontalBox, VerticalBox or ScrollBox child: the Fill weight, 0 or more (1 by default; a child of 2 gets twice the space of a child of 1). Given without sizeRule it makes the child Fill.' },
  translation: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Render translation offset.' },
  shear: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Render shear.' },
  angle: N('Render rotation angle in degrees.'),
  visibility: {
    type: 'string',
    enum: ['Visible', 'Collapsed', 'Hidden', 'HitTestInvisible', 'SelfHitTestInvisible'],
    description: 'Widget visibility state.',
  },
  clipping: {
    type: 'string',
    enum: ['Inherit', 'ClipToBounds', 'ClipToBoundsWithoutIntersecting', 'ClipToBoundsAlways', 'OnDemand'],
    description: 'Widget clipping mode.',
  },
  // Widget content
  text: proseStr('Text content for a text block or button.'),
  fontSize: N('Font size.'),
  colorAndOpacity: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Color and opacity (0-1 values).' },
  cornerRadius: { type: 'number', description: 'Corner radius in pixels for a widget that draws a brush (Image, Button, Border). Switches the brush to a RoundedBox; 0 restores square corners.' },
  outlineColor: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Outline color (0-1 values). With cornerRadius: drawn around a rounded brush. Without it, on a text block (or a button\'s text child): the color of the font\'s outline.' },
  outlineWidth: { type: 'number', description: 'Outline thickness in pixels. With cornerRadius: around a rounded brush. Without it, on a text block (or a button\'s text child): the size of the font\'s outline, the halo the letters read against over a busy backdrop (audit_widget judges a text against an opaque outline 2 or wider); 0 removes it. Any other widget without cornerRadius is refused.' },
  renderOpacity: { type: 'number', description: 'Render opacity (0-1) applied to the widget and everything under it.' },
  hoverSoundPath: S('Sound a Button plays when the pointer moves onto it (SoundCue, SoundWave or MetaSound path); an empty string clears it.'),
  pressSoundPath: S('Sound a Button plays when it is pressed (SoundCue, SoundWave or MetaSound path); an empty string clears it.'),
  justification: S('Text justification of a TextBlock or RichTextBlock: left, center or right. To centre the widget itself in its slot use set_alignment.'),
  fontFamily: S('Font asset for a TextBlock, e.g. /Engine/EngineFonts/Roboto or a project font.'),
  typeface: S('Face of the TextBlock font: Regular, Bold, Italic, Light... A face the font lacks is refused with the list it has.'),
  letterSpacing: { type: 'number', description: 'Extra space between the letters of a TextBlock, in thousandths of an em (0 normal, 100 airy, negative tighter).' },
  copyStyleFrom: S('Name of another TextBlock in the same Widget Blueprint whose font, colour and shadow this one takes; the other fields in the call then apply on top.'),
  autoWrap: B('Enable text auto-wrap.'),
  texturePath: S('Texture asset path for an image or brush.'),
  brushSize: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Brush/image size.' },
  brushColor: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Border brush color.' },
  isEnabled: B('Widget enabled state.'),
  isChecked: B('Checkbox checked state.'),
  minValue: N('Minimum slider/spinbox value.'),
  maxValue: N('Maximum slider/spinbox value.'),
  stepSize: N('Value step size for slider.'),
  delta: N('Spinbox increment.'),
  percent: N('Progress bar percentage (0-1).'),
  fillColorAndOpacity: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Fill color for progress bar.' },
  isMarquee: B('Progress bar marquee mode.'),
  inputType: { type: 'string', enum: ['single', 'multi'], description: 'Text input type.' },
  hintText: S('Placeholder hint text.'),
  options: { type: 'array', items: S('Option string.'), description: 'Combo box options.' },
  selectedOption: S('Selected combo box option.'),
  orientation: { type: 'string', enum: ['Horizontal', 'Vertical'], description: 'Widget orientation.' },
  // Widget panels
  scrollBarVisibility: { type: 'string', enum: ['Visible', 'Collapsed', 'Hidden'], description: 'Scroll bar visibility: Visible shows the bar while the content overflows (always with alwaysShowScrollbar); Collapsed and Hidden show none, Hidden keeping its space.' },
  alwaysShowScrollbar: B('Always show scrollbar.'),
  columnCount: N('Number of columns in a uniform/grid panel.'),
  rowCount: N('Number of rows in a uniform/grid panel.'),
  slotPadding: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Padding between uniform grid slots.' },
  parentName: S('Optional parent panel name to add the widget under.'),
  value: N('Numeric value for a slider, spin box, or animation keyframe.'),
  preset: S('Named anchor preset (e.g. TopCenter) applied in place of anchorMin/anchorMax.'),
  minDesiredSlotWidth: N('Minimum slot width.'),
  minDesiredSlotHeight: N('Minimum slot height.'),
  innerSlotPadding: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Inner wrap box slot padding.' },
  wrapWidth: N('Wrap width for wrap box.'),
  explicitWrapWidth: B('Use explicit wrap width.'),
  widthOverride: N('Width override for size box.'),
  maxDesiredWidth: N('Maximum desired width of a size box.'),
  maxDesiredHeight: N('Maximum desired height of a size box.'),
  contentColorAndOpacity: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Tint (0-1 values) a border applies to its content.' },
  heightOverride: N('Height override for size box.'),
  minDesiredWidth: N('Minimum desired width.'),
  minDesiredHeight: N('Minimum desired height.'),
  stretch: { type: 'string', enum: ['None', 'Fill', 'ScaleToFit', 'ScaleToFitX', 'ScaleToFitY', 'ScaleToFill', 'UserSpecified'], description: 'Scale box stretch mode.' },
  stretchDirection: { type: 'string', enum: ['Both', 'DownOnly', 'UpOnly'], description: 'Scale box stretch direction.' },
  userSpecifiedScale: N('User specified scale value.'),
  // Widget bindings
  bindingSource: S('For bind_text, bind_color, bind_enabled, bind_percent and bind_visibility: the variable (a getter converting it is generated) or pure no-input function the property reads. For bind_on_clicked and bind_on_value_changed: the function the event calls, created with the event inputs when it does not exist.'),
  onHoveredFunction: S('Function the Button calls when the pointer moves onto it; created when it does not exist.'),
  onUnhoveredFunction: S('Function the Button calls when the pointer leaves it; created when it does not exist.'),
  // Widget animation
  animationName: S('Widget animation name.'),
  trackType: { type: 'string', enum: ['transform', 'color', 'opacity', 'renderOpacity', 'translation', 'scale', 'angle', 'shear'], description: 'Animation track type: opacity/renderOpacity (RenderOpacity), color (ColorAndOpacity), translation/scale/angle/shear or transform (RenderTransform).' },
  time: N('Keyframe time.'),
  interpolation: { type: 'string', enum: ['linear', 'cubic', 'constant'], description: 'Keyframe interpolation.' },
  duration: N('Duration in seconds.'),
  // Promoted widget-authoring routes. Names match the native payload fields
  // exactly; a rename here silently stops the handler from reading the value.
  positionX: N('Canvas slot X position, applied only when the parent is a canvas panel.'),
  positionY: N('Canvas slot Y position, applied only when the parent is a canvas panel.'),
  sizeX: N('Slot width in slate units.'),
  sizeY: N('Slot height in slate units.'),
  activeIndex: N('Index shown first by a widget switcher.'),
  stringTableId: S('String table asset backing a localized text binding.'),
  stringKey: S('Key looked up within the string table.'),
  font: S('Font asset path. Omitted keeps the current font; fontSize alone resizes it.'),
  key: S('Localization key assigned to the text widget.'),
  namespace: S('Localization namespace owning the key (default Game).'),
  left: N('Left margin in slate units.'),
  top: N('Top margin in slate units.'),
  right: N('Right margin in slate units.'),
  bottom: N('Bottom margin in slate units.'),
  // Ready-made HUD pieces (add_game_widget) and screens (create_widget_template)
  title: S('Title text: the heading of a menu, settings, inventory, shop or credits screen, or a tracker.'),
  keyLabel: S('Key shown in the interaction prompt badge, such as E.'),
  items: { type: 'array', items: S('Row text.'), description: 'Rows the objective or quest tracker lists, top to bottom.' },
  maxVisibleObjectives: N('Rows the objective tracker shows (1-12, default 3); longer items lists are cut to this.'),
  mapSize: N('Minimap width and height in pixels (default 220).'),
  fadeTime: N('Seconds of the fade: the damage flash (default 0.6) or the loading screen FadeIn animation (0 makes none).'),
  buttons: { type: 'array', items: S('Button label.'), description: 'Button labels, top to bottom: a menu\'s buttons, or a dialog\'s responses (at most 6, in place of responseCount); each becomes <Label>Button.' },
  settingsType: { type: 'string', enum: ['all', 'graphics', 'audio', 'controls'], description: 'Which settings sections the menu holds (default all).' },
  includeProgressBar: B('Whether the loading screen has a progress bar (default true).'),
  elements: {
    type: 'array',
    items: { type: 'string', enum: ['health_bar', 'ammo_counter', 'crosshair', 'minimap', 'compass', 'damage_indicator', 'interaction_prompt', 'objective_tracker', 'quest_tracker'] },
    description: 'HUD pieces the new HUD starts with (default health_bar, crosshair, ammo_counter; [] for an empty canvas).',
  },
  showSpeakerName: B('Whether the dialog shows the speaker name line (default true).'),
  responseCount: N('Placeholder response buttons under the dialog line when buttons names none (0-6, default 3).'),
  columns: N('Grid columns: inventory 1-12 (default 6), shop 1-8 (default 4).'),
  rows: N('Inventory grid rows (1-12, default 4).'),
  segmentCount: N('Radial menu segments (2-12, default 8).'),
  itemCount: N('Placeholder shop item cards when items names none (1-48, default 8).'),
  shopItems: {
    type: 'array',
    items: { type: 'object', properties: { name: S('Item name shown on its card.'), price: N('Price shown on its card.') }, required: ['name', 'price'], additionalProperties: false },
    description: 'Shop items in order (1-48, in place of itemCount): each card shows its name and price, and its button is Item_<n>_Buy, n counting from 1.',
  },
  currency: S('Currency name in the shop header, shown as "<currency>: 0" (default Gold).'),
  entries: {
    type: 'array',
    items: { type: 'object', properties: { title: S('Role or section, such as Music.'), name: S('Name credited.') }, required: ['title', 'name'], additionalProperties: false },
    description: 'Credits entries in order; default is four placeholder sections.',
  },
  // Common output
  success: B('Whether the action succeeded.'),
} as const;

export type PropertyMap = JsonObject;
