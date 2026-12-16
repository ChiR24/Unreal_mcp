// A text block's font outline is the halo its letters read against over a busy backdrop. set_style took outline fields
// for a rounded brush only, so a low-contrast label could only be recoloured, and audit_widget's low_contrast finding
// said nothing of an outline too thin or too faint to count.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const widget = (path: string): string =>
  readFileSync(`plugins/EngineWire/Source/EngineWire/Private/Domains/WidgetAuthoring/${path}`, 'utf8').replace(/\r\n/gu, '\n');

describe('a text block\'s outline', () => {
  it('is set by the outline fields of set_style when no cornerRadius is given', () => {
    const text = widget('Styling/McpWidgetStyleText.h');
    expect(text).toContain('Font.OutlineSettings.OutlineSize = FMath::Max(0, FMath::RoundToInt(static_cast<float>(Width)));');
    expect(text).toContain('Font.OutlineSettings.OutlineColor = FLinearColor(');
    expect(widget('Styling/McpWidgetStyleColor.h')).toContain('!McpApplyTextOutline(Widget, Payload, Applied, bWrite)) {');
  });

  it('is named by a low-contrast finding when it does not count as the backdrop', () => {
    expect(widget('Audit/McpWidgetAuditChecks.cpp')).toContain('if (!Measured.bHalo && Item.OutlineSize > 0.f)');
  });
});
