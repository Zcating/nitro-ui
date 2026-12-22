/**
 * Runtime shims for Hermes on OpenHarmony.
 *
 * Hermes is a bare JavaScript engine: it ships neither `console` nor timers. nitro-ui
 * installs those in `packages/nitro-ui-runtime/src/installGlobals.ts` for the Apple and
 * Android builds. The spike only needs a very small subset, so it installs it here.
 */

interface HermesInternals {
  enqueueJob(callback: () => void): void
}

interface SpikeGlobal {
  queueMicrotask?: (callback: () => void) => void
  setTimeout?: (callback: () => void, delay?: number) => number
  clearTimeout?: (handle: number) => void
  console?: Record<string, unknown>
  HermesInternal?: HermesInternals
  __nitroHost?: { log(message: string): void }
}

const runtime = globalThis as unknown as SpikeGlobal

if (typeof runtime.queueMicrotask !== 'function') {
  const hermes = runtime.HermesInternal
  runtime.queueMicrotask =
    typeof hermes?.enqueueJob === 'function'
      ? (callback: () => void) => hermes.enqueueJob(callback)
      : (callback: () => void) => {
          void Promise.resolve().then(callback)
        }
}

if (typeof runtime.setTimeout !== 'function') {
  // The spike renders synchronously, so a timer only has to run its callback later.
  let nextHandle = 1
  runtime.setTimeout = (callback: () => void): number => {
    const handle = nextHandle++
    runtime.queueMicrotask?.(() => callback())
    return handle
  }
  runtime.clearTimeout = (): void => {}
}

if (typeof runtime.console !== 'object' || runtime.console === null) {
  const write = (level: string) => (...args: unknown[]) => {
    const message = args.map((value) => String(value)).join(' ')
    runtime.__nitroHost?.log(`[${level}] ${message}`)
  }
  runtime.console = {
    log: write('log'),
    info: write('info'),
    warn: write('warn'),
    error: write('error'),
    debug: write('debug'),
  }
}

export {}
