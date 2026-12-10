/**
 * The reply of a write that hands materials to instanced drawing (foliage, an instanced static mesh component's slots,
 * a Packed Level Blueprint, a kit's instanced pieces, Mass agents): the materials whose instanced static mesh usage it
 * set and saved, and those left without it.
 */
export const INSTANCED_USAGE_OUT = {
  materialUsageSet: { type: 'array', items: { type: 'string' }, description: 'Materials drawn as instances that lacked the instanced static mesh usage: it is set and they are saved. The editor sets it only while it draws them, without saving it (and Mass agents it never draws outside Play), so Play or a cooked game drew the default material. On UE 5.8 a material instance holds its own flags; before, its base material. Absent when none lacked it.' },
  materialUsageMissing: { type: 'array', items: { type: 'string' }, description: 'Such materials left without the usage, each "<material> (<usage>): why": engine content, Play running, a material whose domain or base material takes no usage, or one whose asset could not be saved (set in memory only). They draw the default material in Play and in a cooked game. Absent when none.' },
} as const;
