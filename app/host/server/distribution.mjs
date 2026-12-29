/** A profile can only disable updates. Signed builds still need the original
 * shell and Control provenance checks. Older native-only packages did not
 * supply a profile, so their packaged mode is also always manual. */
export function manualDistribution(env = process.env) {
  return env.STRATA_DISTRIBUTION_PROFILE === 'unsigned-manual' ||
    (env.STRATA_PACKAGED === '1' && env.STRATA_NATIVE_ONLY === '1');
}

export const MANUAL_UPDATE_MESSAGE = 'This build requires a manual app update. Install a matching release from the project.';
