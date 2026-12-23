// The gate refuses a change while Play runs unless its record names a play state. Records that told how they change the
// running game's copy were edit-only all the same, so nobody could set a playing actor's variables or measure the frame
// rate of the game, and the refusal contradicted the contract that sent them there.

import { expect, it } from 'vitest';

import { capabilityIndex } from '../support/capability-index.js';

const ACTS_ON_THE_GAME = [
  /(?:while|during) Play[^.;]{0,50}(?:playing (?:copy|actor)|the running game)/iu,
  /playing (?:copy|actor) (?:while|during) Play/iu,
  /run during Play to measure the game/iu,
];

it('a change that says what it does to the running game is allowed while Play runs', () => {
  const refused = capabilityIndex().records
    .filter((record) => record.behavior.effect !== 'read' && !record.availability.editorStates.includes('pie'))
    .filter((record) => ACTS_ON_THE_GAME.some((says) => says.test(record.discovery.summary)))
    .map((record) => record.id);
  expect(refused).toEqual([]);
});

it('the settings and measurements that last for the session work on the running game', () => {
  const states = (id: string): readonly string[] => capabilityIndex().byId.get(id)?.availability.editorStates ?? [];
  for (const id of ['system_control.configure_performance', 'system_control.profile_performance', 'system_control.configure_display', 'system_control.start_session', 'system_control.console_command']) {
    expect(states(id), id).toContain('pie');
  }
});
