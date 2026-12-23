import { z } from 'zod';

const canonicalIdPattern = /^[a-z][a-z0-9_]*(?:\.[a-z][a-z0-9_]*)+$/;
const legacyNamePattern = /^[a-z][a-z0-9_]*$/;

export const CapabilityIdSchema = z.string()
  .min(3)
  .max(160)
  .regex(canonicalIdPattern, 'Expected a lower-snake-case dotted capability ID')
  .brand<'CapabilityId'>();

export const CapabilityAliasSchema = z.string()
  .min(3)
  .max(160)
  .regex(canonicalIdPattern, 'Expected a lower-snake-case dotted capability alias')
  .brand<'CapabilityAlias'>();

export const LegacyToolNameSchema = z.string()
  .min(1)
  .max(80)
  .regex(legacyNamePattern, 'Expected a lower-snake-case legacy tool name')
  .brand<'LegacyToolName'>();

export const LegacyActionNameSchema = z.string()
  .min(1)
  .max(120)
  .regex(legacyNamePattern, 'Expected a lower-snake-case legacy action name')
  .brand<'LegacyActionName'>();

export type CapabilityId = z.infer<typeof CapabilityIdSchema>;
export type CapabilityAlias = z.infer<typeof CapabilityAliasSchema>;
export type LegacyToolName = z.infer<typeof LegacyToolNameSchema>;
export type LegacyActionName = z.infer<typeof LegacyActionNameSchema>;
