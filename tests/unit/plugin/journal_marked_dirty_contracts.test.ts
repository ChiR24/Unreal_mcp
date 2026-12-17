// The change journal learned of an asset change from Modify(), a property event, a save or the asset registry. A
// handler that edits an asset without Modify() (the material graph edits, until they recorded an undo step) reaches none of them: its reply named no
// changed package and so said nothing about undo, while the next undo took back the call before it. Such a handler
// still marks its package dirty, and inside a request of this server the journal now takes that as the call's change.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const events = readFileSync('plugins/EngineWire/Source/EngineWire/Private/Core/Journal/McpChangeJournalEvents.cpp', 'utf8').replace(/\r\n/gu, '\n');

describe('an asset package marked dirty inside a request', () => {
  const handler = events.slice(events.indexOf('void OnMarkedDirty('), events.indexOf('void OnObjectsReplaced('));

  it('is a change of that call, heard for as long as the journal runs', () => {
    expect(handler).toContain('Touch(PackageEntry(Package->GetFName()), JournalModified);');
    expect(events).toContain('GMarkedDirtyHandle = UPackage::PackageMarkedDirtyEvent.AddStatic(&OnMarkedDirty);');
    expect(events).toContain('UPackage::PackageMarkedDirtyEvent.Remove(GMarkedDirtyHandle);');
  });

  it('is nobody\'s outside a request, during undo or redo, and for a level or an actor\'s own package', () => {
    expect(handler).toContain('CurrentBy() != JournalByMcp || GIsTransacting');
    expect(handler).toContain('Package->HasAnyPackageFlags(PKG_PlayInEditor | PKG_ContainsMap)');
    expect(handler).toContain('IsJournalledPackage(Name) && !Name.Contains(TEXT("/__External"))');
  });
});
