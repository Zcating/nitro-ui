#!/usr/bin/env bun
import { resolve } from 'node:path'
import { parseArgs } from 'node:util'

const defaultDevice = '__default__'

/** Allows `nitro-ui harmony build --device` with no serial, using the default hdc target. */
function normalizeHarmonyArguments(args: string[]): string[] {
  if (args[0] !== 'harmony') return args
  const normalized: string[] = []
  for (const [index, argument] of args.entries()) {
    if (argument === '--device') {
      const next = args[index + 1]
      if (next === undefined || next.startsWith('-')) {
        normalized.push(`--device=${defaultDevice}`)
        continue
      }
    }
    normalized.push(argument)
  }
  return normalized
}

try {
  const { values, positionals } = parseArgs({
    args: normalizeHarmonyArguments(process.argv.slice(2)),
    allowPositionals: true,
    options: {
      root: { type: 'string' },
      output: { type: 'string' },
      entry: { type: 'string' },
      'asset-catalog': { type: 'string' },
      'android-assets-dir': { type: 'string' },
      'harmony-assets-dir': { type: 'string' },
      'static-framework-output': { type: 'string' },
      device: { type: 'string' },
      abi: { type: 'string' },
      variant: { type: 'string' },
      platform: { type: 'string' },
      release: { type: 'boolean', default: false },
      clean: { type: 'boolean', default: false },
      xcode: { type: 'boolean', default: false },
      'build-only': { type: 'boolean', default: false },
      'launch-only': { type: 'boolean', default: false },
      'no-install': { type: 'boolean', default: false },
      'skip-build': { type: 'boolean', default: false },
      'test-name-pattern': { type: 'string', short: 't' },
      'test-timeout': { type: 'string' },
      'launch-timeout': { type: 'string' },
      json: { type: 'boolean', default: false },
      complete: { type: 'boolean', default: false },
      help: { type: 'boolean', default: false },
    },
  })
  const workingDirectory = process.cwd()
  const root = resolve(values.root ?? workingDirectory)
  const [command, name] = positionals
  if (values.help || command === undefined) {
    console.log('nitro-ui start [--platform harmony]\nnitro-ui prepare [--clean]\nnitro-ui ios --device <UDID> [--release]\nnitro-ui ios --build-only [--release]\nnitro-ui android --device <adb-serial> [--release] [--launch-only]\nnitro-ui android --build-only [--abi arm64-v8a|x86_64]\nnitro-ui test --platform ios|android [--device <id>] [--skip-build] [-t <name pattern>] [--test-timeout <ms>] [file patterns...]\nnitro-ui module <Name> [--no-install]\nnitro-ui upgrade [--json] [--complete] [--platform ios|android|harmony]\nnitro-ui bundle --output <file> [--release] [--platform ios|android|harmony] [--asset-catalog <directory> | --android-assets-dir <directory> | --harmony-assets-dir <directory>] [--static-framework-output <file.c>]\nnitro-ui harmony prepare|bundle|build|install|run|log [--device [hdc serial]] [--release] [--build-only]')
  } else {
    const rawDevice = values.device
    const device = rawDevice === undefined || rawDevice === defaultDevice ? undefined : rawDevice
    switch (command) {
      case 'start':
        const { start } = await import('./start')
        await start(root, values.platform)
        break
      case 'prepare':
        const { prepare } = await import('./prepare')
        await prepare(root, values.clean)
        break
      case 'ios':
        const { buildIOS } = await import('./buildIOS')
        await buildIOS({ root: root, release: values.release, device: values.device, buildOnly: values['build-only'] })
        break
      case 'android':
        const { buildAndroid } = await import('./buildAndroid')
        await buildAndroid({ root: root, release: values.release, device: values.device, buildOnly: values['build-only'], launchOnly: values['launch-only'], abi: values.abi, variant: values.variant })
        break
      case 'harmony':
        const { harmony } = await import('./harmony')
        await harmony({
          root: root,
          action: name,
          device: device,
          useDevice: rawDevice !== undefined,
          release: values.release,
          buildOnly: values['build-only'],
        })
        break
      case 'bundle':
        const { bundleApp } = await import('./bundleApp')
        await bundleApp({
          root: root,
          release: values.release,
          output: values.output,
          entry: values.entry,
          assetCatalog: values['asset-catalog'],
          androidAssetsDirectory: values['android-assets-dir'],
          harmonyAssetsDirectory: values['harmony-assets-dir'],
          staticFrameworkOutput: values['static-framework-output'],
          platform: values.platform,
          xcode: values.xcode,
        })
        break
      case 'test':
        const { test } = await import('./test')
        await test({
          root: root,
          platform: values.platform,
          device: values.device,
          patterns: positionals.slice(1),
          build: values['skip-build'] === false,
          testNamePattern: values['test-name-pattern'],
          testTimeout: values['test-timeout'],
          launchTimeout: values['launch-timeout'],
        })
        break
      case 'module':
        if (name === undefined) throw new Error('Specify a module name, for example: nitro-ui module Greeter')
        const { createModule } = await import('./createModule')
        await createModule(root, name, values['no-install'] === false)
        break
      case 'upgrade':
        const { upgrade } = await import('./upgrade')
        await upgrade(root, values.complete, values.json, values.platform)
        break
      default:
        throw new Error(`Unknown command: ${command}`)
    }
  }
} catch (error) {
  const message = error instanceof Error ? error.message : String(error)
  console.error(message)
  process.exitCode = 1
}
