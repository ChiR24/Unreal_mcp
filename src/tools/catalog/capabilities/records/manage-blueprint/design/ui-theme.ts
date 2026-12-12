/**
 * UI design system records (2 actions, widget-theme family): compile_ui_theme solves a colour theme, type scale and
 * spacing scale for contrast, keeps them as a theme Blueprint and applies them to Widget Blueprints; audit_ui_theme
 * proves a theme and the widgets it styles.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { buildRecord, WIDGET_PLUGINS } from '../helpers.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../../shared/play-test-props.js';

const FAMILY = 'widget-theme';
const DOMAIN = 'widget';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const THEME_INPUT = {
  themePath: { type: 'string', description: 'The theme Blueprint, made when missing (default /Game/UI/BP_UITheme).' },
  widgetPaths: { type: 'array', items: { type: 'string' }, maxItems: 24, description: 'Widget Blueprints the theme styles (/Game/UI/WBP_MainMenu), at most 24.' },
  resolutions: { type: 'array', items: { type: 'string' }, minItems: 1, maxItems: 6, description: 'Screen sizes each widget is drawn at for the render rule, each "WxH" (default 1920x1080, 1280x720 and 3440x1440).' },
} as const;
const THEME_OUTPUT = { ...BOUNDARY, description: '{colors (each role as #RRGGBB), mode, typeScale [{name, points}] Caption to Display, spacing, pairs [{fore, back, ratio, min}] every pair the theme promises, bodyContrastAchieved}.' };
const AUDIT_OUTPUT = {
  verdict: { type: 'string', description: 'pass; fail; or unproven, nothing broken but a drawing the editor could not make (undrawn).' },
  failed: { type: 'integer', description: 'Checks broken.' },
  widgets: { type: 'integer', description: 'Widget Blueprints judged.' },
  texts: { type: 'integer', description: 'Text blocks judged.' },
  drawings: { type: 'integer', description: 'Widgets drawn, one per widget and size.' },
  undrawn: { type: 'array', items: { type: 'string' }, description: 'Each drawing that could not be made and why (an editor run without a renderer draws nothing).' },
  theme: THEME_OUTPUT,
  rules: { ...BOUNDARY, description: 'theme, conformance, contrast and render, each {checked, failed}.' },
  violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
} as const;

export const WIDGET_THEME_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'blueprint.audit_ui_theme',
    action: 'audit_ui_theme',
    family: FAMILY,
    domain: DOMAIN,
    topics: ['audit ui theme', 'check design system', 'ui colours off theme', 'text contrast too low', 'fonts not on type scale', 'inconsistent ui styling'],
    summary: 'Prove a UI theme and the Widget Blueprints it styles, writing nothing. Rules: theme (every pair the theme promises meets its WCAG contrast, recomputed from the colours stored: text on background and surface, the button label on its three states, Text on the Secondary three, buttons on the page, status colours on both; the type scale rises step by step, and the spacing scale rises); conformance (each text at a type step and in a text colour of the theme, a button label in its family\'s label colour, OnPrimary or Text; each button\'s states those of its family, Primary or Secondary, whichever its colour is nearer; each border Surface; each progress bar\'s fill Primary; each slot padding on the spacing scale; a button, border or bar drawn by art, a texture or material, keeps its art and is not judged by colour, one that draws nothing is not judged, and a text on art may also be OnPrimary); contrast (each text\'s colour against what is drawn under it in the tree: the first thing found walking up from it, an earlier child of an Overlay, an earlier child of a Canvas Panel that holds its middle, a flat button\'s three states, an opaque border or image, else the page; at the theme\'s minimum, large text at its large minimum; a text on art is judged by render); render (each widget drawn offscreen at each of resolutions as the game creates it: no text that does not stand out from what is drawn behind its letters (as audit_widget measures it), none cut off by its box; an editor that cannot draw, as one run without a renderer, leaves the verdict unproven). Refused: NOT_FOUND (no theme Blueprint), NOT_COMPILED (the Blueprint holds no theme), INVALID_ARGUMENT.',
    whenToUse: ['Check that menus and HUDs keep to the theme and stay readable, after a widget was added or restyled by hand.'],
    whenNotToUse: ['Making or applying a theme: compile_ui_theme.', 'Layout problems of one widget (overlaps, safe area): audit_widget.'],
    inputProps: THEME_INPUT,
    outputProps: AUDIT_OUTPUT,
    effect: 'read',
    latency: 'interactive',
    resources: 'medium',
    plugins: WIDGET_PLUGINS,
    exampleInput: { action: 'audit_ui_theme', themePath: '/Game/UI/BP_UITheme', widgetPaths: ['/Game/UI/WBP_MainMenu', '/Game/UI/WBP_HUD'] },
  }),
  buildRecord({
    id: 'blueprint.compile_ui_theme',
    action: 'compile_ui_theme',
    family: FAMILY,
    domain: DOMAIN,
    topics: ['ui theme', 'design system', 'colour palette for ui', 'dark mode ui', 'light mode ui', 'type scale', 'consistent menu styling', 'accessible colours', 'restyle all menus', 'ui style guide'],
    summary: 'Make a UI design system and style Widget Blueprints with it. Colour roles (Background, Surface, Text, TextMuted, Primary, PrimaryHover, PrimaryPressed, OnPrimary, Secondary, SecondaryHover, SecondaryPressed, Accent, Danger, Success, Warning) are solved in OKLCH from primaryColor (and accentColor, backgroundColor, mode): each keeps the hue and chroma asked of it and moves only its lightness, the least it must, until every pair drawn together meets its WCAG contrast (text minContrast on the background and surface, bodyContrast for body text when it can be had, buttons uiContrast on the page, the button label minContrast on all three states), mapped into sRGB by lowering chroma. Secondary is the quiet button: the surface raised a step further off the page, its three states holding Text at minContrast. A type scale (Caption, Small, Body, Subtitle, Title, Headline, Display: baseFontSize times scaleRatio per step, whole points, none under minFontSize) and a spacing scale (spacingUnit times 0, 0.5, 1, 1.5, 2, 3, 4, 6, 8). Kept as a theme Blueprint of variables (Theme<Role> Linear Colors, ThemeTypeScale, ThemeSpacing) a widget graph reads; asked with no colour, contrast or scale while that Blueprint exists, its tokens are reused (one written before the Secondary roles gets them solved and written back). Applied to each of widgetPaths: text to the nearest type step (but a one-line text whose layout fixes its room, a fixed Canvas Panel box of its own or one it sits in through a Border, Button, Overlay or Size Box, down a Horizontal Box or across a Vertical Box, less their padding and a button\'s own, and that held its line there but would not hold the larger nearest step, takes the step below, so the theme does not push text out of a layout it was given: textsHeldInBox) and its role\'s colour (on a flat button its family\'s label, OnPrimary or Text; a coloured text to the status colour nearest its hue, a grey one to Text or TextMuted by lightness; a text on art keeps its side first, OnPrimary when its lightness is nearer that than Text, so dark ink on a gold button stays dark), buttons\' states to their family, Primary or Secondary, whichever their own colour is nearer in OKLab (seen over the page at their opacity), so a dark tab stays a quiet button and a bright one stays loud; borders to Surface at their own opacity, progress bars, slot padding to the nearest spacing step; compiled and saved. A button, border or bar drawn by art (a texture or material brush: a styled panel, a gradient button) keeps its art, since a tint would multiply it, and a border or button that draws nothing at rest stays a layout widget (keptArt counts the first). What a text is read against is what is drawn under it: a picture or art panel earlier in its Overlay (or under it in its Canvas Panel) counts as art, an opaque one as its colour. Proved by audit_ui_theme (proof, verdict). With keepPlayTest, kept as a Play test of the open level: each Widget Blueprint is put on the player\'s screen and its texts, buttons and borders are judged in the theme\'s colours and sizes as the running game draws them, so a Construct script or game code that restyles a widget, or a later edit off the theme, fails it. Refused: THEME_IMPOSSIBLE (names the pair that cannot reach its contrast), INVALID_ARGUMENT, INVALID_THEME (a reused theme Blueprint whose scales were edited off their shape), WRITE_FAILED.',
    whenToUse: ['A game\'s menus and HUD need one consistent, readable look: a colour palette, font sizes and spacing applied to every widget.'],
    whenNotToUse: ['Checking a theme: audit_ui_theme.', 'Styling one widget by hand: set_style or set_font.'],
    inputProps: {
      ...THEME_INPUT,
      primaryColor: { type: 'string', description: 'The brand colour, #RRGGBB (default #3B82F6); its hue and chroma are kept.' },
      accentColor: { type: 'string', description: 'Second colour, #RRGGBB (default the primary\'s complement).' },
      backgroundColor: { type: 'string', description: 'The page colour, #RRGGBB, kept as given; it sets the mode: dark when white text stands further off it than black, so text goes on the side with the most contrast.' },
      mode: { type: 'string', enum: ['dark', 'light'], description: 'Without backgroundColor: a dark or light page (default dark).' },
      minContrast: { type: 'number', minimum: 3, maximum: 21, description: 'Text on its backgrounds (default 4.5, WCAG AA).' },
      bodyContrast: { type: 'number', minimum: 3, maximum: 21, description: 'Body text on the page when it can be had (default 7, WCAG AAA).' },
      uiContrast: { type: 'number', minimum: 1.5, maximum: 21, description: 'Buttons and bars against the page (default 3).' },
      baseFontSize: { type: 'number', minimum: 6, maximum: 96, description: 'Body text in points (default 18).' },
      scaleRatio: { type: 'number', minimum: 1.05, maximum: 2, description: 'Each type step over the one below (default 1.25).' },
      minFontSize: { type: 'number', minimum: 6, maximum: 48, description: 'No step below it (default 12).' },
      spacingUnit: { type: 'number', minimum: 1, maximum: 64, description: 'The spacing unit in Slate units (default 8).' },
      ...PLAY_TEST_IN,
    },
    outputProps: {
      ...PLAY_TEST_OUT,
      playTestFactsOmitted: { type: 'integer', description: 'With keepPlayTest: the style values left out of the kept test, which checks the first 160 (text colour and size, button tints, border colours, widget by widget).' },
      themePath: { type: 'string', description: 'The theme Blueprint.' },
      reused: { type: 'boolean', description: 'The tokens came from the theme Blueprint, not a new solve.' },
      theme: THEME_OUTPUT,
      widgets: { type: 'array', items: { ...BOUNDARY, description: '{widgetPath, texts, textsResized, textsHeldInBox (texts given the step below to stay in their boxes), buttons, secondaryButtons (of those, styled Secondary), borders, progressBars, paddingsSnapped, keptArt (buttons, borders and bars drawn by art, left as drawn), saved}.' } },
      verdict: { type: 'string', description: 'The proof\'s verdict: pass, fail or unproven.' },
      proof: { ...BOUNDARY, description: 'audit_ui_theme on what was written.' },
    },
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    latency: 'interactive',
    resources: 'medium',
    plugins: WIDGET_PLUGINS,
    exampleInput: { action: 'compile_ui_theme', primaryColor: '#E4572E', mode: 'dark', widgetPaths: ['/Game/UI/WBP_MainMenu'] },
  }),
];
