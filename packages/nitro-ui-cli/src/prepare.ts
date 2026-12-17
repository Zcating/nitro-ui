import { rm } from 'node:fs/promises'
import { join, resolve } from 'node:path'
import { readAppConfig } from './appConfig'
import { writeAppPackage } from './appPackage'
import { directoryExists, writeChanged } from './files'
import { linkNativePackages } from './linkNativePackages'
import { discoverModules, generateModules, linkIOSModules, linkSwiftPackage, type NativeModule } from './nativeModules'
import { packageDirectory } from './packageDirectory'
import { prepareAndroid } from './prepareAndroid'
import { prepareHarmony } from './prepareHarmony'
import { upgradeStatus } from './upgrade'

export async function prepare(root: string, clean: boolean): Promise<void> {
  const config = await readAppConfig(root)
  const frameworkDirectory = resolve(import.meta.dir, '..')
  const providerName = config.layoutEngine ?? 'nitro-ui-layout-starlight'
  const providerRoot = config.layoutEngine === undefined ? frameworkDirectory : root
  const provider = packageDirectory(providerName, providerRoot)
  const modules = await discoverModules(root, config.modules)
  await generateModules({ root: root, frameworkDirectory: frameworkDirectory, modules: modules, clean: clean })
  const ios = resolve(root, config.ios.project)
  // Xcode doesn't run on Windows, and the Swift package links include file links that need Developer Mode there.
  if (process.platform !== 'win32' && await directoryExists(ios)) {
    const iosModules: NativeModule[] = []
    for (const module of modules) {
      const header = join(module.directory, 'nitrogen/generated/apple/c++/include', module.name, `${module.name}Autolinking.hpp`)
      if (await Bun.file(header).exists()) iosModules.push(module)
    }
    const nativeDirectory = join(root, '.nitro/native')
    const moduleNames = iosModules.map((module) => module.wrapper)
    moduleNames.push('layout-provider')
    await linkNativePackages({ directory: nativeDirectory, frameworkDirectory: frameworkDirectory, moduleNames: moduleNames })
    const linkedProvider = join(nativeDirectory, 'layout-provider')
    await linkSwiftPackage(linkedProvider, provider, true)
    await linkIOSModules(root, iosModules)
    await writeAppPackage(root, iosModules)
    const cli = join(frameworkDirectory, 'src/cli.ts')
    const settings = [
      `NITRO_PROJECT_ROOT = ${root}`,
      `NITRO_CLI_PATH = ${cli}`,
      `NITRO_BUN_BINARY = ${process.execPath}`,
    ]
    const configuration = settings.join('\n')
    const configurationPath = join(root, '.nitro/NitroUI.xcconfig')
    await writeChanged(configurationPath, `${configuration}\n`)
  }
  const android = resolve(root, config.android.project)
  if (await directoryExists(android)) await prepareAndroid(root, frameworkDirectory, modules, provider)
  await prepareHarmony(root, frameworkDirectory, config)
  const status = await upgradeStatus(root)
  const statusPath = join(root, '.nitro/upgrade.json')
  const contents = JSON.stringify(status, undefined, 2)
  await writeChanged(statusPath, `${contents}\n`)
  if (clean) {
    const buildDirectory = join(root, '.nitro/build')
    const androidBuild = join(root, '.nitro/android/runtime-build')
    const androidCxx = join(root, '.nitro/android/cxx')
    const harmony = join(root, '.nitro/harmony')
    await rm(buildDirectory, { recursive: true, force: true })
    await rm(androidBuild, { recursive: true, force: true })
    await rm(androidCxx, { recursive: true, force: true })
    await rm(harmony, { recursive: true, force: true })
  }
  console.log(`Prepared ${config.name}: resolved framework sources and ${modules.length} app modules.`)
  if (status.status === 'pending') console.log('Native project changes are pending. Run nitro-ui upgrade to read the migration guides.')
}
