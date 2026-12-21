import { join, resolve } from 'node:path'
import { readAppConfig } from './appConfig'
import { packageDirectory } from './packageDirectory'

export async function start(root: string, platform?: string): Promise<void> {
  const config = await readAppConfig(root)
  const bundler = packageDirectory('nitro-ui-bundler', resolve(import.meta.dir, '..'))
  const args = [
    process.execPath, join(bundler, 'src/dev.ts'), resolve(root, config.entry),
    '--react-compiler', String(config.reactCompiler),
    '--root', root,
    '--plugins', JSON.stringify(config.bundler.plugins),
  ]
  if (platform === 'harmony') {
    args.push('--platform', 'harmony')
  } else {
    args.push(
      '--ios-project', resolve(root, config.ios.project),
      '--ios-scheme', config.ios.scheme,
    )
  }
  const server = Bun.spawn(args, { cwd: root, stdin: 'inherit', stdout: 'inherit', stderr: 'inherit' })
  process.exitCode = await server.exited
}
