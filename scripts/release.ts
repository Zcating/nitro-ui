import { cp, mkdir, readdir, rm, writeFile } from 'node:fs/promises'
import { basename, dirname, join, relative, resolve, sep } from 'node:path'
import { parseArgs } from 'node:util'
import { z } from 'zod'
import { nativePackages } from '../packages/nitro-ui-cli/src/nativePackages'
import { run } from '../packages/nitro-ui-cli/src/run'
import { checkGitHubRelease, checkReleaseSource, publishGitHubRelease, releaseNotes } from './releaseGitHub'
import { compilerVersion, hostCompilers } from './hermesCompilers'
import { archiveIntegrity, publishedIntegrity } from './releaseRegistry'

const manifestSchema = z.object({
  name: z.string(),
  version: z.string(),
  description: z.string().optional(),
  dependencies: z.record(z.string(), z.string()).optional(),
  devDependencies: z.record(z.string(), z.string()).optional(),
  optionalDependencies: z.record(z.string(), z.string()).optional(),
  peerDependencies: z.record(z.string(), z.string()).optional(),
  scripts: z.record(z.string(), z.string()).optional(),
  files: z.array(z.string()).optional(),
  publishConfig: z.object({ tag: z.string() }).passthrough(),
}).passthrough()
const rootSchema = z.object({ workspaces: z.object({ catalog: z.record(z.string(), z.string()) }) })
const root = resolve(import.meta.dir, '..')
const hermesDirectories = new Set(['API', 'external', 'include', 'lib', 'public', 'cmake', 'utils', 'android', 'doc'])
const hermesExternals = new Set(['CMakeLists.txt', 'dragonbox', 'dtoa', 'fast_float', 'llvh', 'zip'])
const webSocketDirectories = new Set(['lib', 'include', 'cmake', 'contrib', 'plugins', 'scripts', 'lwsws', 'win32port'])
const { values } = parseArgs({
  args: process.argv.slice(2),
  options: {
    version: { type: 'string' },
    publish: { type: 'boolean', default: false },
    verify: { type: 'boolean', default: false },
    notes: { type: 'boolean', default: false },
  },
})
if (values.publish && values.version !== undefined) throw new Error('Prepare the version with --version, land the release commit, then run with --publish.')
if (values.notes && (values.publish || values.verify || values.version !== undefined)) throw new Error('Use --notes on its own to preview the current version.')
const requestedVersion = z.string().regex(/^\d+\.\d+\.\d+(?:-alpha\.\d+)?$/).optional().parse(values.version)
const rootManifestPath = join(root, 'package.json')
const rootContents: unknown = await Bun.file(rootManifestPath).json()
const rootManifest = rootSchema.parse(rootContents)
const directory = join(root, 'packages')
const packageDirectories = await readdir(directory)
const sharedPackages = new Set(['nitro-ffigen', 'nitro-hermes', 'nitro-mmkv', 'nitro-networking'])
const packages = []
for (const name of packageDirectories) {
  const source = join(directory, name)
  const path = join(source, 'package.json')
  const exists = await Bun.file(path).exists()
  if (exists === false) continue
  const contents: unknown = await Bun.file(path).json()
  const manifest = manifestSchema.parse(contents)
  const frameworkPackage = manifest.name.startsWith('nitro-ui-')
  const starterPackage = manifest.name === 'create-nitro-ui'
  if (frameworkPackage === false && starterPackage === false && sharedPackages.has(manifest.name) === false) continue
  if (requestedVersion !== undefined) {
    manifest.version = requestedVersion
    const serialized = JSON.stringify(manifest, undefined, 2)
    await writeFile(path, `${serialized}\n`)
  }
  const readmePath = join(source, 'README.md')
  const readmeFile = Bun.file(readmePath)
  const hasReadme = await readmeFile.exists()
  packages.push({ source: source, manifest: manifest, readme: hasReadme ? readmePath : undefined })
}
if (requestedVersion !== undefined) await run(['bun', 'install', '--ignore-scripts'], root)
const packageVersions = packages.map((item) => item.manifest.version)
const releaseVersions = new Set(packageVersions)
const [releaseVersion] = releaseVersions
if (releaseVersion === undefined || releaseVersions.size !== 1) throw new Error('All NitroUI packages must have the same release version.')
if (values.notes) {
  const release = await releaseNotes(releaseVersion)
  console.log(release.notes)
  process.exit(0)
}
if (values.publish) await checkReleaseSource()
const release = values.publish ? await releaseNotes(releaseVersion) : undefined
const alreadyReleased = release !== undefined && checkGitHubRelease(release.tag, release.commit, release.prerelease)
const versionEntries = packages.map((item) => [item.manifest.name, item.manifest.version] as const)
const versions = new Map(versionEntries)
const hostVersion = await compilerVersion()
const linuxCompilers = 'nitro-hermes-linux-x64'
const macCompilers = 'nitro-hermes-darwin-arm64'
const windowsCompilers = 'nitro-hermes-windows64'
versions.set(linuxCompilers, hostVersion)
versions.set(macCompilers, hostVersion)
versions.set(windowsCompilers, hostVersion)
const packageDocs = []
for (const { manifest, readme } of packages) {
  if (readme === undefined) continue
  const link = `- [${manifest.name}](https://www.npmjs.com/package/${manifest.name}/v/${manifest.version})`
  const entry = manifest.description !== undefined ? `${link}: ${manifest.description}` : link
  packageDocs.push(entry)
}
packageDocs.sort()
const outputDirectory = join(root, '.release')
await rm(outputDirectory, { recursive: true, force: true })
await mkdir(outputDirectory, { recursive: true })
const archives = []
for (const item of packages) {
  const { source, manifest, readme } = item
  const directoryName = basename(source)
  const destination = join(outputDirectory, directoryName)
  await mkdir(destination, { recursive: true })
  const files = manifest.files?.slice() ?? ['src']
  const native = nativePackages.find((entry) => entry.name === manifest.name)
  if (native !== undefined) files.push(...native.files)
  switch (manifest.name) {
    case 'nitro-ui-cli':
      files.push('ios', 'android', 'harmony', 'native', 'templates', 'skills', 'upgrades', 'native-project.json', 'tsconfig.json')
      break
    case 'create-nitro-ui':
      files.push('template')
      break
    case 'nitro-mmkv':
      files.push('Package.swift', 'ios', 'android', 'harmony', 'cpp', 'nitrogen/generated')
      break
    case 'nitro-ui-glass':
      files.push('Package.swift', 'ios', 'android', 'harmony', 'nitrogen/generated')
      break
    case 'nitro-ui-layout':
      // This package exposes generated declarations rather than a JavaScript entry.
      files.splice(0, 1)
      break
  }
  const nitroConfig = join(source, 'nitro.json')
  const hasNitroConfig = await Bun.file(nitroConfig).exists()
  if (hasNitroConfig) files.push('nitro.json')
  for (const file of files) {
    const sourcePath = join(source, file)
    const destinationPath = join(destination, file)
    const parent = dirname(destinationPath)
    await mkdir(parent, { recursive: true })
    await cp(sourcePath, destinationPath, {
      recursive: true,
      dereference: true,
      filter(path) {
        const name = basename(path)
        if (name === '.git' || name === '.build' || name === 'node_modules' || name === '.swiftpm' || name === '.gradle' || name === '.cxx' || name === '.kotlin' || name === 'build') return false
        if (manifest.name === 'nitro-ui-core' && file === 'third-party') {
          const relativePath = relative(sourcePath, path)
          const [dependency, entry, directory] = relativePath.split(sep)
          if (dependency === 'simdutf-swift') {
            if (entry === 'Sources') return directory === undefined || directory === 'CSimdUTF'
            if (entry === 'simdutf') return directory === undefined || directory === 'src' || directory === 'include' || directory.startsWith('LICENSE')
            return entry === undefined || entry === 'LICENSE' || entry === 'NOTICE'
          }
          return entry === undefined || entry === 'src' || entry === 'include' || entry === 'LICENSE-MIT' || entry === 'LICENSE-APACHE'
        }
        if (manifest.name === 'nitro-networking' && file === 'third-party') {
          const relativePath = relative(sourcePath, path)
          const [dependency, entry] = relativePath.split(sep)
          if (dependency === 'libwebsockets' && entry !== undefined) {
            const directory = webSocketDirectories.has(entry)
            const topLevelFile = entry.includes('.')
            return directory || topLevelFile || entry === 'LICENSE'
          }
        }
        if (manifest.name === 'nitro-hermes' && file === 'hermes') {
          const relativePath = relative(sourcePath, path)
          if (relativePath === '') return true
          const [directory, external] = relativePath.split(sep)
          if (directory === undefined) return false
          if (relativePath === 'CMakeLists.txt' || directory === 'LICENSE' || directory === 'PATENTS') return true
          if (hermesDirectories.has(directory) === false) return false
          if (directory === 'external' && external !== undefined) return hermesExternals.has(external)
        }
        return true
      },
    })
  }
  const license = join(root, 'LICENSE')
  const licenseDestination = join(destination, 'LICENSE')
  await cp(license, licenseDestination)
  if (readme !== undefined) {
    const readmeDestination = join(destination, 'README.md')
    await cp(readme, readmeDestination)
  }
  if (manifest.name === 'nitro-ui-cli') {
    const index = join(destination, 'package-docs.md')
    const entries = packageDocs.join('\n')
    await writeFile(index, `# NitroUI package READMEs\n\n${entries}\n`)
    files.push('package-docs.md')
  }
  for (const dependencies of [manifest.dependencies, manifest.peerDependencies, manifest.optionalDependencies]) {
    if (dependencies === undefined) continue
    for (const [name, range] of Object.entries(dependencies)) {
      if (range === 'workspace:*') {
        const version = versions.get(name)
        if (version === undefined) throw new Error(`Cannot resolve workspace dependency ${name}`)
        dependencies[name] = version
      } else if (range === 'catalog:') {
        const version = rootManifest.workspaces.catalog[name]
        if (version === undefined) throw new Error(`Cannot resolve catalog dependency ${name}`)
        dependencies[name] = version
      }
    }
  }
  delete manifest.devDependencies
  delete manifest.scripts
  manifest.files = files
  manifest.repository = { type: 'git', url: 'git+https://github.com/margelo/nitro-ui.git', directory: `packages/${directoryName}` }
  const contents = JSON.stringify(manifest, undefined, 2)
  const path = join(destination, 'package.json')
  await writeFile(path, `${contents}\n`)
  const archiveName = `${directoryName}-${manifest.version}.tgz`
  const archive = join(outputDirectory, archiveName)
  await run(['bun', 'pm', 'pack', '--ignore-scripts', '--quiet', '--filename', archive], destination)
  archives.push({ name: manifest.name, version: manifest.version, archive: archive, tag: manifest.publishConfig.tag })
}
console.log(`Packed ${archives.length} packages in ${outputDirectory}`)
if (values.publish) {
  const identity = Bun.spawn(['npm', 'whoami'], { cwd: root, stdout: 'pipe', stderr: 'inherit' })
  const response = new Response(identity.stdout)
  const username = await response.text()
  const status = await identity.exited
  if (status !== 0 || username.trim() !== 'hannojg') throw new Error('Sign in to npm as hannojg before publishing.')
  if (process.platform !== 'darwin' || process.arch !== 'arm64') throw new Error('Publish the SDK from an Apple Silicon Mac.')
  for (const { name, host } of [{ name: linuxCompilers, host: 'Linux' }, { name: windowsCompilers, host: 'Windows' }]) {
    const staged = await publishedIntegrity(name, hostVersion)
    if (staged === undefined) throw new Error(`Approve the ${host} CI stage for ${name}@${hostVersion} with 2FA on npm before releasing the SDK.`)
  }
  await hostCompilers(hostVersion, 'publish')
  while (await publishedIntegrity(macCompilers, hostVersion) === undefined) {
    console.log(`Waiting for npm to make ${macCompilers}@${hostVersion} available.`)
    await Bun.sleep(30_000)
  }
  for (const item of archives) {
    const published = await publishedIntegrity(item.name, item.version)
    if (published !== undefined) {
      const integrity = await archiveIntegrity(item.archive)
      if (published !== integrity) throw new Error(`${item.name}@${item.version} already exists with different contents. Use a new release version.`)
      console.log(`Already published ${item.name}@${item.version}`)
      continue
    }
    console.log(`Publishing ${item.name}`)
    await run(['npm', 'publish', item.archive, '--access', 'public', '--tag', item.tag, '--loglevel', 'warn'], root)
  }
}
if (values.verify) {
  for (const name of [linuxCompilers, macCompilers, windowsCompilers]) {
    const available = await publishedIntegrity(name, hostVersion)
    if (available === undefined) throw new Error(`Awaiting publication of ${name}@${hostVersion}.`)
  }
}
if (values.publish || values.verify) {
  const pending = new Set(archives)
  while (pending.size !== 0) {
    for (const item of pending) {
      const published = await publishedIntegrity(item.name, item.version)
      if (published === undefined) continue
      const integrity = await archiveIntegrity(item.archive)
      if (published !== integrity) throw new Error(`Published contents differ for ${item.name}@${item.version}.`)
      pending.delete(item)
    }
    if (pending.size === 0) break
    const unavailable = Array.from(pending, (item) => `${item.name}@${item.version}`)
    const names = unavailable.join(', ')
    if (values.publish === false) throw new Error(`Still awaiting publication on npm: ${names}.`)
    console.log(`Waiting 30 seconds for npm to make these versions public: ${names}.`)
    await Bun.sleep(30_000)
  }
  console.log(`Verified all ${archives.length} package versions and their contents on npm.`)
}
if (release !== undefined) {
  if (alreadyReleased) {
    console.log(`GitHub release ${release.tag} is already published.`)
  } else {
    await publishGitHubRelease(release.tag, release.commit, release.notes, release.prerelease, outputDirectory)
  }
}
