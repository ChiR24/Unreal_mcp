import path from 'node:path';

/**
 * The project folder from UE_PROJECT_PATH, which may name the .uproject file or its folder. Read at call time;
 * undefined when unset.
 */
export function projectRootFromEnv(): string | undefined {
    const projectPath = process.env.UE_PROJECT_PATH;
    if (!projectPath) return undefined;
    return projectPath.toLowerCase().endsWith('.uproject') ? path.dirname(projectPath) : projectPath;
}
