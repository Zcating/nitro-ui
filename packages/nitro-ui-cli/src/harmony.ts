import { existsSync, readdirSync } from 'node:fs'
import { homedir } from 'node:os'
import { join, resolve } from 'node:path'
import { readAppConfig } from './appConfig'
import { ensureHarmonyProject, prepareHarmony, readHarmonyProject, type HarmonyProject } from './prepareHarmony'
import { run } from './run'

type DevEco = {
  node: string
  hvigor: string
  ohpm: string
  sdkHome: string
}

function findDevEco(): DevEco {
  const configured = process.env.DEVECO_HOME
  const candidates: string[] = []
  if (configured !== undefined && configured.length > 0) candidates.push(configured)
  candidates.push('/Applications/DevEco-Studio.app')
  candidates.push(join(homedir(), 'Applications/DevEco-Studio.app'))
  const home = candidates.find((candidate) => existsSync(candidate))
  if (home === undefined) throw new Error('Set DEVECO_HOME to your DevEco Studio installation.')
  const node = join(home, 'Contents/tools/node/bin/node')
  const hvigor = join(home, 'Contents/tools/hvigor/bin/hvigorw.js')
  const ohpm = join(home, 'Contents/tools/ohpm/bin/ohpm')
  if (existsSync(node) === false) throw new Error(`Missing the DevEco Studio node binary at ${node}.`)
  if (existsSync(hvigor) === false) throw new Error(`Missing hvigor at ${hvigor}.`)
  if (existsSync(ohpm) === false) throw new Error(`Missing ohpm at ${ohpm}.`)
  const sdkHome = process.env.DEVECO_SDK_HOME ?? join(home, 'Contents/sdk')
  return { node: node, hvigor: hvigor, ohpm: ohpm, sdkHome: sdkHome }
}

function findHdc(): string {
  const configured = process.env.HDC
  if (configured !== undefined && configured.length > 0) return configured
  const onPath = Bun.which('hdc')
  if (onPath !== null) return onPath
  const sdkRoot = join(homedir(), 'Library/OpenHarmony/Sdk')
  if (existsSync(sdkRoot)) {
    for (const version of readdirSync(sdkRoot).sort().reverse()) {
      const candidate = join(sdkRoot, version, 'toolchains/hdc')
      if (existsSync(candidate)) return candidate
    }
  }
  throw new Error('Add hdc to PATH or set HDC to its path.')
}

function outputDirectory(project: HarmonyProject): string {
  return join(project.directory, 'entry/build/default/outputs/default')
}

function signedHap(project: HarmonyProject): string {
  const outputs = outputDirectory(project)
  const path = join(outputs, 'entry-default-signed.hap')
  if (existsSync(path)) return path
  throw new Error(
    `No signed HAP at ${join(outputs, 'entry-default-signed.hap')}. ` +
      'Add a signing configuration to the app\'s harmony/build-profile.json5, then rebuild.',
  )
}

async function build(root: string, release: boolean): Promise<HarmonyProject> {
  const config = await readAppConfig(root)
  const frameworkDirectory = resolve(import.meta.dir, '..')
  await ensureHarmonyProject(root)
  const project = await prepareHarmony(root, frameworkDirectory, config)
  if (project === undefined) throw new Error('The HarmonyOS project is missing.')
  const toolchain = findDevEco()
  await run([toolchain.ohpm, 'install'], project.directory)
  const mode = release ? 'release' : 'debug'
  await run([
    toolchain.node,
    toolchain.hvigor,
    'assembleHap',
    '--no-daemon',
    '--mode',
    'module',
    '-p',
    'product=default',
    '-p',
    `module=${project.entryModule}@default`,
    '-p',
    `buildMode=${mode}`,
  ], project.directory, { DEVECO_SDK_HOME: toolchain.sdkHome })
  const outputs = outputDirectory(project)
  const signed = join(outputs, 'entry-default-signed.hap')
  const unsigned = join(outputs, 'entry-default-unsigned.hap')
  let built: string | undefined
  if (existsSync(signed)) built = signed
  else if (existsSync(unsigned)) built = unsigned
  if (built === undefined) throw new Error(`hvigor finished without a HAP under ${outputs}.`)
  console.log(`Built ${project.bundleName}: ${built}`)
  return project
}

function hdcCommand(device: string | undefined): string[] {
  const hdc = findHdc()
  return device === undefined ? [hdc] : [hdc, '-t', device]
}

async function install(project: HarmonyProject, device: string | undefined): Promise<void> {
  await run([...hdcCommand(device), 'install', signedHap(project)], project.directory)
}

async function start(project: HarmonyProject, device: string | undefined): Promise<void> {
  await run([...hdcCommand(device), 'shell', 'aa', 'start', '-a', project.ability, '-b', project.bundleName], project.directory)
}

async function existingProject(root: string): Promise<HarmonyProject> {
  const config = await readAppConfig(root)
  const project = await readHarmonyProject(root, config)
  if (project === undefined) throw new Error('No HarmonyOS project. Run nitro-ui harmony prepare first.')
  return project
}

export async function harmony(options: {
  root: string
  action: string | undefined
  device: string | undefined
  release: boolean
}): Promise<void> {
  const { root, action, device, release } = options
  switch (action) {
    case 'prepare': {
      const config = await readAppConfig(root)
      const frameworkDirectory = resolve(import.meta.dir, '..')
      const project = await ensureHarmonyProject(root)
      await prepareHarmony(root, frameworkDirectory, config)
      console.log(`Prepared ${project.bundleName}: ${project.directory}`)
      break
    }
    case 'build': {
      await build(root, release)
      break
    }
    case 'install': {
      await install(await existingProject(root), device)
      break
    }
    case 'run': {
      const project = await existingProject(root)
      await install(project, device)
      await start(project, device)
      break
    }
    case undefined:
      throw new Error('Specify a harmony action: prepare, build, install or run.')
    default:
      throw new Error(`Unknown harmony action: ${action}. Use prepare, build, install or run.`)
  }
}
