// audit_widget judges a Widget Blueprint as it is drawn. Three findings it gave on screens that were fine: every text
// inside a retainer box read as covered (it is drawn through the retainer's texture, so the drawing's text layers hold
// none of its glyphs), a headline a hundredth taller than its box read as cut off, and a label was out of line with the
// full-screen vignette or the backdrop it is drawn on.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const source = (path: string): string => readFileSync(`plugins/EngineWire/${path}`, 'utf8').replace(/\r\n/gu, '\n');
const rules = source('Resources/Rules/widget.dl');
const audit = 'Source/EngineWire/Private/Domains/WidgetAuthoring/Audit';

describe('audit_widget on a screen that is fine', () => {
  it('judges a text inside a retainer box from its pixels, not as covered', () => {
    expect(source(`${audit}/McpWidgetAuditCollect.cpp`)).toContain(
      'Item.bRetained = Parent.bRetained || Cast<URetainerBox>(Child->GetParent()) != nullptr;');
    expect(source(`${audit}/McpWidgetAuditContrast.cpp`)).toContain(
      'bLayers && Item.bTextBlock && !Item.bRetained ? Layers->Codes.Find(Item.Name) : nullptr');
  });

  it('lets a text run a unit, or a hundredth of its box, over before it is cut off', () => {
    expect(rules).toContain('dx > lx + max(1.0, 0.01 * lx).');
    expect(rules).toContain('dy > ly + max(1.0, 0.01 * ly).');
    expect(rules).not.toMatch(/d[xy] > l[xy] \+ 1\.0\./u);
  });

  it('does not line a widget up with one it is drawn on', () => {
    const layered = '(min(ax1, bx1) - max(ax0, bx0)) * (min(ay1, by1) - max(ay0, by0)) <';
    for (const relation of ['stacked', 'beside']) {
      const rule = rules.slice(rules.indexOf(`${relation}(a, b) :- box(`));
      expect(rule.slice(0, rule.indexOf('.\n'))).toContain(layered);
    }
  });
});
