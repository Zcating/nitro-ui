import nitroHermes from 'libnitrohermes.so'

/**
 * The OpenHarmony runtime of nitro-ui.
 *
 * The native module is the Node-API glue that ships next to this file. It links against
 * `libhermes.so`, the Hermes engine that was cross compiled with the OpenHarmony NDK.
 *
 * `evaluate` runs JavaScript inside Hermes and returns the result as a string.
 * `getTree` returns the view tree that a React reconciler built, one `id|type|text`
 * entry per line.
 */
export class NitroHermesRuntime {
  /** Runs JavaScript inside Hermes and returns the result of the last expression. */
  static evaluate(source: string): string {
    return nitroHermes.evaluate(source)
  }

  /** Returns whether the native module contains a Static Hermes unit. */
  static hasStaticFramework(): boolean {
    return nitroHermes.hasStaticFramework()
  }

  /** Runs the Static Hermes unit that was compiled into the native module. */
  static evaluateStaticFramework(): string {
    return nitroHermes.evaluateStaticFramework()
  }

  /** Returns the view tree that the JavaScript side built. */
  static getTree(): string {
    return nitroHermes.getTree()
  }

  /** Returns the Hermes version the engine was built from. */
  static getVersion(): string {
    return nitroHermes.getVersion()
  }
}

export { nitroHermes }
export default NitroHermesRuntime
