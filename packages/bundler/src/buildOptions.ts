import type { InputOptions } from 'rolldown'
import type { BundleOptions } from './bundle'
import { inlinePlatform } from './inlinePlatform'
import { nativeAssets } from './nativeAssets'
import { optimizeNitroReexports } from './optimizeNitroReexports'
import { appPlugins } from './plugins'
import { reactCompiler } from './reactCompiler'
import { removeRuntimeImports } from './removeRuntimeImports'

export function buildOptions(entry: string, options: BundleOptions): InputOptions {
  const mode = options.mode ?? 'development'
  const assets = nativeAssets(entry, { assetCatalog: options.assetCatalog, androidAssetsDirectory: options.androidAssetsDirectory, harmonyAssetsDirectory: options.harmonyAssetsDirectory })
  const plugins = options.platform === undefined ? [assets, optimizeNitroReexports()] : [inlinePlatform(options.platform), assets, optimizeNitroReexports()]
  const compiler = options.reactCompiler === false ? [] : [reactCompiler()]
  return {
    input: entry,
    plugins: [appPlugins(options.appPlugins, options.platform, mode), ...plugins, ...compiler, removeRuntimeImports()],
    platform: 'neutral',
    resolve: {
      conditionNames: ['nitro-ui'],
      mainFields: ['module', 'main'],
    },
    transform: {
      // Selects React's development or production build.
      define: {
        __DEV__: mode === 'development' ? 'true' : 'false',
        'process.env.NODE_ENV': JSON.stringify(mode),
      },
    },
    onLog(level, log, handler) {
      // Rolldown would otherwise turn it into a missing global at runtime.
      handler(log.code === 'UNRESOLVED_IMPORT' ? 'error' : level, log)
    },
  }
}
