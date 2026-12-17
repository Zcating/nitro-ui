#!/usr/bin/env bun
import { cp, mkdir, readdir, unlink, writeFile } from 'node:fs/promises'
import { basename, join, resolve } from 'node:path'
import { parseArgs } from 'node:util'
import { z } from 'zod'
import { initializeIOS } from 'nitro-ui-cli/init-ios'
import { initializeAndroid } from 'nitro-ui-cli/init-android'
import { initializeHarmony } from 'nitro-ui-cli/init-harmony'
import manifest from '../package.json'

try {
  const { positionals, values } = parseArgs({
    args: process.argv.slice(2),
    allowPositionals: true,
    options: {
      'no-install': { type: 'boolean', default: false },
      help: { type: 'boolean', default: false },
    },
  })
  const [destination] = positionals
  if (values.help || destination === undefined) {
    console.log('Usage: bunx create-nitro-ui MyApp [--no-install]')
  } else {
    const directory = resolve(destination)
    const name = basename(directory)
    const nameSchema = z.string().regex(/^[A-Za-z][A-Za-z0-9]*$/, 'Use an app name containing letters and numbers, starting with a letter.')
    nameSchema.parse(name)
    await mkdir(directory, { recursive: true })
    const files = await readdir(directory)
    if (files.length !== 0) throw new Error(`${directory} must be empty.`)
    const template = resolve(import.meta.dir, '../template')
    await cp(template, directory, { recursive: true })
    const packageName = name.toLowerCase()
    const dependencies = {
      'nitro-ui-core': manifest.version,
      'nitro-ui-renderer': manifest.version,
      'nitro-ui-navigation': manifest.version,
      'nitro-ui-glass': manifest.version,
      'nitro-ui-cli': manifest.version,
      react: '19.3.0',
    }
    const appManifest = {
      name: packageName,
      private: true,
      type: 'module',
      workspaces: ['Modules/*'],
      scripts: {
        postinstall: 'nitro-ui prepare',
        start: 'nitro-ui start',
        ios: 'nitro-ui ios',
        android: 'nitro-ui android',
        harmony: 'nitro-ui harmony build --device',
        typecheck: 'tsc --noEmit',
      },
      dependencies: dependencies,
      devDependencies: { '@types/react': '19.3.0', typescript: '7.0.2' },
    }
    const packagePath = join(directory, 'package.json')
    const packageContents = JSON.stringify(appManifest, undefined, 2)
    await writeFile(packagePath, `${packageContents}\n`)
    const config = { name: name, modules: ['Modules/*', 'node_modules/nitro-ui-glass'] }
    const configContents = JSON.stringify(config, undefined, 2)
    const configPath = join(directory, 'app.json')
    await writeFile(configPath, `${configContents}\n`)
    const ignorePath = join(directory, 'gitignore')
    const ignoreContents = await Bun.file(ignorePath).text()
    const destinationIgnore = join(directory, '.gitignore')
    await writeFile(destinationIgnore, ignoreContents)
    await unlink(ignorePath)
    await initializeIOS({ root: directory, bundleIdentifier: `com.example.${packageName}`, displayName: name })
    await initializeAndroid({ root: directory, applicationId: `com.example.${packageName}`, name: name })
    await initializeHarmony({ root: directory, bundleName: `com.example.${packageName}`, displayName: name })
    if (values['no-install'] === false) {
      const child = Bun.spawn(['bun', 'install'], { cwd: directory, stdout: 'inherit', stderr: 'inherit' })
      const status = await child.exited
      if (status !== 0) throw new Error(`Dependency installation exited with status ${status}.`)
    }
    console.log(`Created ${name}.\n\ncd ${destination}\nbun run start\n\nPress i or a in the dev server to build and open the app. Open ios/NitroUI.xcodeproj to build in Xcode. Open android/ in Android Studio or run bun run android --device <adb serial>. Run bun run harmony to build and open the HarmonyOS project. Your native code and project settings live in ios/, android/ and harmony/.`)
  }
} catch (error) {
  const message = error instanceof Error ? error.message : String(error)
  console.error(message)
  process.exitCode = 1
}
