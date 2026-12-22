import { existsSync, readdirSync } from 'node:fs'
import { copyFile, mkdir, readFile, unlink, writeFile } from 'node:fs/promises'
import { homedir } from 'node:os'
import { join, resolve } from 'node:path'
import { bundle } from 'nitro-ui-bundler'
import { z } from 'zod'
import { readAppConfig, type AppConfig } from './appConfig'
import { assertHarmonyValueTypesSupported } from './harmonyTypesGuard'
import { isMissingFile, writeChanged } from './files'
import { packageDirectory } from './packageDirectory'
import { ensureHarmonyProject, prepareHarmony, readHarmonyProject, type HarmonyProject } from './prepareHarmony'
import { run } from './run'

type DevEco = {
  node: string
  hvigor: string
  ohpm: string
  sdkHome: string
}

const logMarker = 'NITRO_UI_HARMONY'
const nativeLogTag = 'NitroUI/Harmony'
const bundleFileName = 'nitro-ui-harmony.js'
const rawfilePath = 'entry/src/main/resources/rawfile'

const bundleNameSchema = z
  .string()
  .max(127)
  .regex(/^[A-Za-z][A-Za-z0-9_]*(?:\.[A-Za-z][A-Za-z0-9_]*)+$/, 'Use a HarmonyOS bundle name such as com.example.app.')

const appManifestSchema = z
  .object({
    app: z
      .object({
        bundleName: z.string().min(1),
        versionCode: z.number().optional(),
        versionName: z.string().optional(),
      })
      .passthrough(),
  })
  .passthrough()

const signingMaterialSchema = z
  .object({
    certpath: z.string().min(1),
    keyAlias: z.string().min(1),
    keyPassword: z.string().min(1),
    profile: z.string().min(1),
    signAlg: z.string().min(1).optional(),
    storeFile: z.string().min(1),
    storePassword: z.string().min(1),
  })
  .passthrough()

const signingConfigSchema = z
  .object({
    name: z.string().min(1),
    type: z.string().min(1),
    material: signingMaterialSchema,
  })
  .passthrough()

const signingConfigsSchema = z.array(signingConfigSchema)

const buildProductSchema = z
  .object({
    name: z.string().min(1),
    signingConfig: z.string().min(1).optional(),
  })
  .passthrough()

const buildProfileSchema = z
  .object({
    app: z
      .object({
        products: z.array(buildProductSchema).optional(),
        signingConfigs: z.array(signingConfigSchema).optional(),
      })
      .passthrough(),
  })
  .passthrough()

const buildMetadataSchema = z.object({
  bundleName: z.string().min(1),
  hap: z.string().min(1),
  ability: z.string().min(1),
})

type SigningConfig = z.infer<typeof signingConfigSchema>
type BuildProfile = z.infer<typeof buildProfileSchema>
type BuildMetadata = z.infer<typeof buildMetadataSchema>

type HarmonyTooling = {
  hermesBuildDirectory: string
  hermesOutputDirectory: string
  hermesScript: string
  runtimeBuildDirectory: string
  runtimeOutputDirectory: string
  runtimeScript: string
  jobs: string
}

type BuildPlan = {
  appPath: string
  appOriginal: string
  appNext: string
  writeApp: boolean
  profilePath: string
  profileOriginal: string
  profileNext: string
  writeProfile: boolean
  bundleName: string
  committedBundleName: string
  signingProfile: string | undefined
  profileBundleName: string | undefined
}

type BuiltHap = {
  project: HarmonyProject
  hap: string
  signed: boolean
  bundleName: string
}

function findDevEco(): DevEco {
  const candidates: string[] = []
  const configured = process.env.DEVECO_HOME
  if (configured !== undefined && configured.length > 0) candidates.push(configured)
  const sdk = process.env.DEVECO_SDK_HOME
  if (sdk !== undefined && sdk.endsWith('/Contents/sdk')) {
    candidates.push(sdk.slice(0, -'/Contents/sdk'.length))
  }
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

function signedHapPath(project: HarmonyProject): string {
  return join(outputDirectory(project), 'entry-default-signed.hap')
}

function unsignedHapPath(project: HarmonyProject): string {
  return join(outputDirectory(project), 'entry-default-unsigned.hap')
}

function hdcCommand(device: string | undefined): string[] {
  const hdc = findHdc()
  return device === undefined || device.length === 0 ? [hdc] : [hdc, '-t', device]
}

function expandHome(path: string): string {
  if (path === '~') return homedir()
  if (path.startsWith('~/')) return join(homedir(), path.slice(2))
  return path
}

function errorMessage(error: unknown): string {
  return error instanceof Error ? error.message : String(error)
}

function parseJsonc<T>(text: string, schema: z.ZodType<T>, source: string): T {
  let parsed: unknown
  try {
    parsed = Bun.JSONC.parse(text)
  } catch (error) {
    throw new Error(`Could not parse ${source}: ${errorMessage(error)}`)
  }
  const result = schema.safeParse(parsed)
  if (result.success === false) throw new Error(`Invalid ${source}: ${result.error.message}`)
  return result.data
}

async function readProfileBundleName(path: string): Promise<string | undefined> {
  try {
    const contents = await readFile(path)
    const match = /"bundle-name"\s*:\s*"([^"]*)"/.exec(contents.toString('latin1'))
    if (match === null) return undefined
    return match[1]
  } catch (error) {
    if (isMissingFile(error)) return undefined
    throw error
  }
}

async function restoreBackup(path: string): Promise<void> {
  const backup = `${path}.bak`
  if (existsSync(backup) === false) return
  const original = await readFile(backup)
  await writeFile(path, original)
  await unlink(backup)
  console.log(`Restored ${path} left modified by an interrupted build.`)
}

async function recoverOverrides(projectDirectory: string): Promise<void> {
  await restoreBackup(join(projectDirectory, 'AppScope/app.json5'))
  await restoreBackup(join(projectDirectory, 'build-profile.json5'))
}

function replaceBundleName(text: string, bundleName: string): string {
  const expression = /^(\s*"bundleName"\s*:\s*)"[^"]*"/m
  if (expression.test(text) === false) throw new Error('AppScope/app.json5 has no bundleName field.')
  const replaced = text.replace(expression, `$1"${bundleName}"`)
  const manifest = parseJsonc(replaced, appManifestSchema, 'AppScope/app.json5')
  if (manifest.app.bundleName !== bundleName) {
    throw new Error(`Could not rewrite the bundle name in AppScope/app.json5 to '${bundleName}'.`)
  }
  return replaced
}

function withSigning(profile: BuildProfile, configs: SigningConfig[]): BuildProfile {
  const [first] = configs
  if (first === undefined) throw new Error('At least one signing configuration is required.')
  const products =
    profile.app.products === undefined
      ? undefined
      : profile.app.products.map((product) => ({ ...product, signingConfig: first.name }))
  const app: BuildProfile['app'] = { ...profile.app, signingConfigs: configs }
  if (products !== undefined) app.products = products
  return { ...profile, app: app }
}

async function createBuildPlan(project: HarmonyProject): Promise<BuildPlan> {
  const appPath = join(project.directory, 'AppScope/app.json5')
  const profilePath = join(project.directory, 'build-profile.json5')
  const localSigningPath = join(project.directory, 'signing.local.json')
  const appOriginal = await readFile(appPath, 'utf8')
  const profileOriginal = await readFile(profilePath, 'utf8')
  const appManifest = parseJsonc(appOriginal, appManifestSchema, appPath)
  const committedBundleName = appManifest.app.bundleName
  const buildProfile = parseJsonc(profileOriginal, buildProfileSchema, profilePath)

  let localConfigs: SigningConfig[] | undefined
  if (existsSync(localSigningPath)) {
    let parsedSigning: unknown
    try {
      parsedSigning = JSON.parse(await readFile(localSigningPath, 'utf8'))
    } catch (error) {
      throw new Error(`Could not parse ${localSigningPath}: ${errorMessage(error)}`)
    }
    const result = signingConfigsSchema.safeParse(parsedSigning)
    if (result.success === false) throw new Error(`Invalid ${localSigningPath}: ${result.error.message}`)
    if (result.data.length === 0) {
      throw new Error(`${localSigningPath} has to contain a non-empty array of signing configs.`)
    }
    localConfigs = result.data
  }

  const override = process.env.NITRO_UI_HARMONY_SIGNING_PROFILE
  const overrideProfilePath = override !== undefined && override.length > 0 ? expandHome(override) : undefined
  const existingConfigs = buildProfile.app.signingConfigs ?? []
  const applyOverride = (configs: SigningConfig[]): SigningConfig[] => {
    if (overrideProfilePath === undefined) return configs
    return configs.map((config) => ({
      ...config,
      material: { ...config.material, profile: overrideProfilePath },
    }))
  }
  const effectiveConfigs = applyOverride(localConfigs ?? existingConfigs)
  const [firstConfig] = effectiveConfigs
  const signingProfile = firstConfig?.material.profile
  const profileBundleName = signingProfile === undefined ? undefined : await readProfileBundleName(signingProfile)

  const requestedOverride = process.env.NITRO_UI_HARMONY_BUNDLE_NAME
  const requestedBundleName =
    requestedOverride !== undefined && requestedOverride.length > 0 ? requestedOverride : committedBundleName
  bundleNameSchema.parse(requestedBundleName)

  let bundleName = requestedBundleName
  if (profileBundleName !== undefined && profileBundleName !== bundleName) {
    if (requestedOverride !== undefined && requestedOverride.length > 0) {
      throw new Error(
        `The signing profile ${signingProfile ?? ''} is bound to the bundle name '${profileBundleName}', ` +
          `but NITRO_UI_HARMONY_BUNDLE_NAME is '${bundleName}'. ` +
          `Use '${profileBundleName}', or remove signing.local.json to build an unsigned HAP.`,
      )
    }
    console.warn(
      `The signing profile is bound to the bundle name '${profileBundleName}'. ` +
        `Building and signing with that name; AppScope/app.json5 keeps '${committedBundleName}'. ` +
        `Set NITRO_UI_HARMONY_BUNDLE_NAME='${profileBundleName}' to make the choice explicit.`,
    )
    bundleName = profileBundleName
  }
  bundleNameSchema.parse(bundleName)

  const writeApp = bundleName !== committedBundleName
  const appNext = writeApp ? replaceBundleName(appOriginal, bundleName) : appOriginal

  const applySigning = localConfigs !== undefined || (overrideProfilePath !== undefined && existingConfigs.length > 0)
  const finalProfile = applySigning ? withSigning(buildProfile, effectiveConfigs) : buildProfile
  const profileNext = applySigning ? `${JSON.stringify(finalProfile, undefined, 2)}\n` : profileOriginal
  const writeProfile = applySigning && profileNext !== profileOriginal

  return {
    appPath: appPath,
    appOriginal: appOriginal,
    appNext: appNext,
    writeApp: writeApp,
    profilePath: profilePath,
    profileOriginal: profileOriginal,
    profileNext: profileNext,
    writeProfile: writeProfile,
    bundleName: bundleName,
    committedBundleName: committedBundleName,
    signingProfile: signingProfile,
    profileBundleName: profileBundleName,
  }
}

function harmonyTooling(frameworkDirectory: string): HarmonyTooling {
  const hermesDirectory = packageDirectory('nitro-hermes', frameworkDirectory)
  const runtimeDirectory = packageDirectory('nitro-ui-runtime', frameworkDirectory)
  const hermesBuildDirectory = process.env.NITRO_UI_HERMES_BUILD_DIR ?? join(hermesDirectory, '.build')
  const runtimeBuildDirectory = process.env.NITRO_UI_HARMONY_RUNTIME_BUILD_DIR ?? join(runtimeDirectory, '.build')
  const runtimeOutputDirectory = process.env.NITRO_UI_RUNTIME_OUTPUT_DIR ?? join(runtimeBuildDirectory, 'output')
  return {
    hermesBuildDirectory: hermesBuildDirectory,
    hermesOutputDirectory: join(hermesBuildDirectory, 'output'),
    hermesScript: join(hermesDirectory, 'harmony/build-ohos.sh'),
    runtimeBuildDirectory: runtimeBuildDirectory,
    runtimeOutputDirectory: runtimeOutputDirectory,
    runtimeScript: join(runtimeDirectory, 'harmony/build-ohos.sh'),
    jobs: process.env.NITRO_UI_HARMONY_JOBS ?? process.env.ORCA_BUILD_JOBS ?? '2',
  }
}

async function ensureHermes(tools: HarmonyTooling, cwd: string): Promise<void> {
  if (existsSync(tools.hermesScript) === false) throw new Error(`Missing ${tools.hermesScript}.`)
  const environment = {
    NITRO_UI_HARMONY_BUILD_DIR: tools.hermesBuildDirectory,
    NITRO_UI_HARMONY_OUTPUT_DIR: tools.hermesOutputDirectory,
    NITRO_UI_HARMONY_JOBS: tools.jobs,
  }
  const shermes = join(tools.hermesBuildDirectory, 'hermes-host/bin/shermes')
  if (existsSync(shermes) === false) {
    console.log('Building the Static Hermes host compilers (shermes, hermesc)')
    await run([tools.hermesScript, 'host'], cwd, environment)
  }
  const engine = join(tools.hermesOutputDirectory, 'libhermes.so')
  if (existsSync(engine) === false) {
    console.log('Building the OpenHarmony Hermes engine (libhermes.so)')
    await run([tools.hermesScript, 'ohos'], cwd, environment)
  }
}

async function compileFramework(tools: HarmonyTooling, cwd: string, bundlePath: string): Promise<string> {
  const environment = {
    NITRO_UI_HARMONY_BUILD_DIR: tools.hermesBuildDirectory,
    NITRO_UI_HARMONY_OUTPUT_DIR: tools.hermesOutputDirectory,
    NITRO_UI_HARMONY_JOBS: tools.jobs,
  }
  console.log(`Compiling ${bundlePath} into a Static Hermes unit`)
  await run([tools.hermesScript, 'framework', bundlePath], cwd, environment)
  const framework = join(tools.hermesBuildDirectory, 'framework/framework.c')
  if (existsSync(framework) === false) throw new Error(`The Static Hermes unit was not written to ${framework}.`)
  return framework
}

async function buildRuntime(tools: HarmonyTooling, cwd: string, framework: string): Promise<string> {
  const environment = {
    NITRO_UI_HARMONY_BUILD_DIR: tools.runtimeBuildDirectory,
    NITRO_UI_HARMONY_OUTPUT_DIR: tools.runtimeOutputDirectory,
    NITRO_UI_HARMONY_FRAMEWORK_SOURCE: framework,
    NITRO_UI_HARMONY_JOBS: tools.jobs,
    NITRO_UI_HERMES_BUILD_DIR: tools.hermesBuildDirectory,
    NITRO_UI_HERMES_OUTPUT_DIR: tools.hermesOutputDirectory,
  }
  console.log('Building libnitroui.so and packaging nitro-ui-ohos.har')
  await run([tools.runtimeScript], cwd, environment)
  const har = join(tools.runtimeOutputDirectory, 'nitro-ui-ohos.har')
  if (existsSync(har) === false) throw new Error(`The runtime HAR was not written to ${har}.`)
  return har
}

async function bundleHarmony(root: string, config: AppConfig, project: HarmonyProject): Promise<string> {
  const rawfile = join(project.directory, rawfilePath)
  const output = join(rawfile, bundleFileName)
  const assets = join(rawfile, 'nitro-assets')
  await mkdir(rawfile, { recursive: true })
  await bundle(resolve(root, config.entry), output, {
    mode: 'production',
    platform: 'harmony',
    harmonyAssetsDirectory: assets,
    reactCompiler: config.reactCompiler,
    appPlugins: { root: root, entries: config.bundler.plugins },
  })
  if (existsSync(output) === false) throw new Error(`The JavaScript bundle was not written to ${output}.`)
  return output
}

async function copyRuntimeHar(project: HarmonyProject, har: string): Promise<string> {
  const directory = join(project.directory, 'libs')
  await mkdir(directory, { recursive: true })
  const destination = join(directory, 'nitro-ui-ohos.har')
  await copyFile(har, destination)
  return destination
}

async function removeIfExists(path: string): Promise<void> {
  try {
    await unlink(path)
  } catch (error) {
    if (isMissingFile(error) === false) throw error
  }
}

async function writeBuildMetadata(root: string, metadata: BuildMetadata): Promise<void> {
  await writeChanged(join(root, '.nitro/harmony/build.json'), `${JSON.stringify(metadata, undefined, 2)}\n`)
}

async function readBuildMetadata(root: string): Promise<BuildMetadata | undefined> {
  const path = join(root, '.nitro/harmony/build.json')
  try {
    const contents = await readFile(path, 'utf8')
    return buildMetadataSchema.parse(JSON.parse(contents))
  } catch (error) {
    if (isMissingFile(error)) return undefined
    return undefined
  }
}

function locateBuiltHap(project: HarmonyProject): { hap: string; signed: boolean } {
  const signed = signedHapPath(project)
  if (existsSync(signed)) return { hap: signed, signed: true }
  const unsigned = unsignedHapPath(project)
  if (existsSync(unsigned)) return { hap: unsigned, signed: false }
  throw new Error(`hvigor finished without a HAP under ${outputDirectory(project)}.`)
}

async function buildHarmony(
  root: string,
  config: AppConfig,
  project: HarmonyProject,
  options: { release: boolean; frameworkDirectory: string },
): Promise<BuiltHap> {
  await recoverOverrides(project.directory)
  assertHarmonyValueTypesSupported(options.frameworkDirectory)
  const plan = await createBuildPlan(project)
  const toolchain = findDevEco()
  const tools = harmonyTooling(options.frameworkDirectory)

  const bundlePath = await bundleHarmony(root, config, project)
  await ensureHermes(tools, root)
  const framework = await compileFramework(tools, root, bundlePath)
  const runtimeHar = await buildRuntime(tools, root, framework)
  await copyRuntimeHar(project, runtimeHar)

  console.log('Resolving the ohpm dependencies')
  await run([toolchain.ohpm, 'install'], project.directory)

  const applied: Array<{ path: string; original: string }> = []
  try {
    await removeIfExists(signedHapPath(project))
    await removeIfExists(unsignedHapPath(project))
    if (plan.writeApp) {
      await writeFile(`${plan.appPath}.bak`, plan.appOriginal)
      applied.push({ path: plan.appPath, original: plan.appOriginal })
      await writeFile(plan.appPath, plan.appNext)
    }
    if (plan.writeProfile) {
      await writeFile(`${plan.profilePath}.bak`, plan.profileOriginal)
      applied.push({ path: plan.profilePath, original: plan.profileOriginal })
      await writeFile(plan.profilePath, plan.profileNext)
    }
    if (plan.signingProfile !== undefined) {
      console.log(`Signing with profile ${plan.signingProfile}`)
    }
    if (plan.bundleName !== plan.committedBundleName) {
      console.log(`Building with bundle name ${plan.bundleName} (AppScope/app.json5 keeps ${plan.committedBundleName})`)
    }
    const mode = options.release ? 'release' : 'debug'
    console.log('Assembling the HAP with hvigor')
    try {
      await run(
        [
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
        ],
        project.directory,
        { DEVECO_SDK_HOME: toolchain.sdkHome },
      )
    } catch (error) {
      if (plan.profileBundleName !== undefined && plan.profileBundleName !== plan.bundleName) {
        throw new Error(
          `${errorMessage(error)}\nThe signing profile is bound to '${plan.profileBundleName}', ` +
            `but this build carries '${plan.bundleName}'.`,
        )
      }
      throw error
    }
    const built = locateBuiltHap(project)
    await writeBuildMetadata(root, {
      bundleName: plan.bundleName,
      hap: built.hap,
      ability: project.ability,
    })
    return {
      project: project,
      hap: built.hap,
      signed: built.signed,
      bundleName: plan.bundleName,
    }
  } finally {
    for (const item of applied) {
      await writeFile(item.path, item.original)
      await removeIfExists(`${item.path}.bak`)
    }
  }
}

async function outputOf(command: string[], cwd: string): Promise<string> {
  const child = Bun.spawn(command, { cwd: cwd, stdout: 'pipe', stderr: 'pipe' })
  const [stdout, stderr, status] = await Promise.all([
    new Response(child.stdout).text(),
    new Response(child.stderr).text(),
    child.exited,
  ])
  if (status !== 0) {
    const detail = stderr.trim()
    throw new Error(`${command[0]} exited with status ${status}${detail.length > 0 ? `: ${detail}` : ''}`)
  }
  return stdout
}

function filterLogLines(text: string, bundleName: string): string[] {
  const appPrefix = `/${bundleName}/`
  return text
    .split(/\r?\n/)
    .map((line) => line.trim())
    .filter(
      (line) =>
        line.length > 0 &&
        (line.includes(logMarker) ||
          line.includes(nativeLogTag) ||
          line.includes('NitroUI:') ||
          line.includes(`${appPrefix}JSAPP:`) ||
          line.includes(`${appPrefix}NitroUI/Harmony:`)),
    )
}

async function clearLogs(prefix: string[], cwd: string): Promise<void> {
  try {
    await outputOf([...prefix, 'shell', 'hilog -r'], cwd)
  } catch {
    // Clearing the hilog buffer is best-effort.
  }
}

async function waitForLogs(prefix: string[], cwd: string, bundleName: string): Promise<string[]> {
  const command = [...prefix, 'shell', 'hilog -x']
  const deadline = Date.now() + 12000
  let lines: string[] = []
  while (Date.now() < deadline) {
    await Bun.sleep(1000)
    let output = ''
    try {
      output = await outputOf(command, cwd)
    } catch {
      continue
    }
    lines = filterLogLines(output, bundleName)
    if (lines.some((line) => line.includes(`${logMarker}: content loaded`))) {
      await Bun.sleep(1500)
      try {
        lines = filterLogLines(await outputOf(command, cwd), bundleName)
      } catch {
        // Keep the lines captured before the final read.
      }
      break
    }
  }
  return lines
}

async function installHap(project: HarmonyProject, hap: string, device: string | undefined): Promise<void> {
  await run([...hdcCommand(device), 'install', '-r', hap], project.directory)
}

async function deployAndWatch(
  project: HarmonyProject,
  device: string | undefined,
  hap: string | undefined,
  bundleName: string,
  ability: string,
): Promise<void> {
  const prefix = hdcCommand(device)
  if (hap !== undefined) await installHap(project, hap, device)
  await clearLogs(prefix, project.directory)
  const output = await outputOf([...prefix, 'shell', 'aa', 'start', '-a', ability, '-b', bundleName], project.directory)
  const startOutput = output.trim()
  if (startOutput.length > 0) console.log(startOutput)
  if (/failed|error/i.test(startOutput) && /success/i.test(startOutput) === false) {
    throw new Error(`Could not start ${bundleName}/${ability}: ${startOutput}`)
  }
  const lines = await waitForLogs(prefix, project.directory, bundleName)
  if (lines.length === 0) {
    console.warn(`No hilog lines matched marker ${logMarker} or bundle ${bundleName}.`)
    return
  }
  console.log(`Logs for ${bundleName} (marker ${logMarker}):`)
  for (const line of lines) console.log(`  ${line}`)
  if (lines.some((line) => line.includes(logMarker)) === false) {
    console.warn(`The ${logMarker} marker was not found in the captured logs.`)
  }
}

async function existingProject(root: string): Promise<HarmonyProject> {
  const config = await readAppConfig(root)
  await recoverOverrides(resolve(root, config.harmony.project))
  const project = await readHarmonyProject(root, config)
  if (project === undefined) throw new Error('No HarmonyOS project. Run nitro-ui harmony prepare first.')
  return project
}

function requireSignedHap(project: HarmonyProject): string {
  const path = signedHapPath(project)
  if (existsSync(path)) return path
  throw new Error(
    `No signed HAP at ${path}. Add a signing configuration in harmony/signing.local.json, then run nitro-ui harmony build.`,
  )
}

async function resolveRunBundleName(root: string, project: HarmonyProject): Promise<string> {
  const override = process.env.NITRO_UI_HARMONY_BUNDLE_NAME
  if (override !== undefined && override.length > 0) return override
  const metadata = await readBuildMetadata(root)
  if (metadata !== undefined && existsSync(metadata.hap)) return metadata.bundleName
  return project.bundleName
}

export async function harmony(options: {
  root: string
  action: string | undefined
  device: string | undefined
  useDevice?: boolean
  release: boolean
  buildOnly?: boolean
}): Promise<void> {
  const { root, action, device, release } = options
  const useDevice = options.useDevice ?? false
  const buildOnly = options.buildOnly ?? false
  const frameworkDirectory = resolve(import.meta.dir, '..')
  switch (action) {
    case 'prepare': {
      const config = await readAppConfig(root)
      await recoverOverrides(resolve(root, config.harmony.project))
      await ensureHarmonyProject(root)
      const project = await prepareHarmony(root, frameworkDirectory, config)
      if (project === undefined) throw new Error('The HarmonyOS project is missing.')
      console.log(`Prepared ${project.bundleName}: ${project.directory}`)
      break
    }
    case 'bundle': {
      const config = await readAppConfig(root)
      await recoverOverrides(resolve(root, config.harmony.project))
      await ensureHarmonyProject(root)
      const project = await prepareHarmony(root, frameworkDirectory, config)
      if (project === undefined) throw new Error('The HarmonyOS project is missing.')
      const output = await bundleHarmony(root, config, project)
      console.log(`Bundled ${project.bundleName}: ${output}`)
      break
    }
    case 'build': {
      const config = await readAppConfig(root)
      await recoverOverrides(resolve(root, config.harmony.project))
      await ensureHarmonyProject(root)
      const project = await prepareHarmony(root, frameworkDirectory, config)
      if (project === undefined) throw new Error('The HarmonyOS project is missing.')
      const built = await buildHarmony(root, config, project, {
        release: release,
        frameworkDirectory: frameworkDirectory,
      })
      console.log(`Built ${built.bundleName}: ${built.hap} (${built.signed ? 'signed' : 'unsigned'})`)
      if (useDevice && buildOnly === false) {
        if (built.signed === false) {
          throw new Error(
            `The HAP at ${built.hap} is unsigned. Add a signing configuration in harmony/signing.local.json, then rebuild.`,
          )
        }
        await deployAndWatch(built.project, device, built.hap, built.bundleName, built.project.ability)
      }
      break
    }
    case 'install': {
      const project = await existingProject(root)
      await installHap(project, requireSignedHap(project), device)
      break
    }
    case 'run': {
      const project = await existingProject(root)
      const hap = requireSignedHap(project)
      const bundleName = await resolveRunBundleName(root, project)
      await deployAndWatch(project, device, hap, bundleName, project.ability)
      break
    }
    case 'log': {
      const project = await existingProject(root)
      const bundleName = await resolveRunBundleName(root, project)
      const prefix = hdcCommand(device)
      const lines = await waitForLogs(prefix, project.directory, bundleName)
      if (lines.length === 0) {
        console.warn(`No hilog lines matched marker ${logMarker} or bundle ${bundleName}.`)
      } else {
        for (const line of lines) console.log(line)
      }
      break
    }
    case undefined:
      throw new Error('Specify a harmony action: prepare, bundle, build, install, run or log.')
    default:
      throw new Error(`Unknown harmony action: ${action}. Use prepare, bundle, build, install, run or log.`)
  }
}
