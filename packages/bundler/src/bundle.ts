import { resolve } from 'node:path'
import { build } from 'rolldown'
import type { BundlePlatform } from './inlinePlatform'
import { buildOptions } from './buildOptions'
import type { AppPlugins } from './plugins'

export type { AppPlugins, BundlerPluginContext, BundlerPluginFactory, PluginEntry } from './plugins'

export type BundleMode = 'development' | 'production'

/** Controls a {@linkcode bundle} build and its generated native resources. */
export interface BundleOptions {
  /** Selects React's build. Defaults to development. */
  mode?: BundleMode
  /** Output directory for the generated .xcassets catalog. Replaced on each build. */
  assetCatalog?: string
  /** Generated Android inputs for native resource packaging. Replaced on each build. */
  androidAssetsDirectory?: string
  /** Generated HarmonyOS rawfile inputs for native resource packaging. Replaced on each build. */
  harmonyAssetsDirectory?: string
  /** Keeps only this platform's values from `Platform.select` calls. */
  platform?: BundlePlatform
  /** Runs the React Compiler on the app's own code. Defaults to true. */
  reactCompiler?: boolean
  /** The app's own bundler plugins, which run before NitroUI's. */
  appPlugins?: AppPlugins
}

// The dev server sends this before the app bundle.
export function bundleDevClient(file?: string) {
  return bundle(resolve(import.meta.dir, 'client/index.ts'), file)
}

export function bundle(entry: string, file?: string, options: BundleOptions = {}) {
  const input = buildOptions(entry, options)
  return build({
    ...input,
    write: Boolean(file),
    output: {
      file,
      format: 'iife',
      name: 'NitroExample',
    },
  })
}
