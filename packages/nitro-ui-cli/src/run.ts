export async function run(command: string[], cwd: string, environment?: Record<string, string>): Promise<void> {
  const env = environment === undefined ? process.env : { ...process.env, ...environment }
  const child = Bun.spawn(command, { cwd: cwd, env: env, stdin: 'inherit', stdout: 'inherit', stderr: 'inherit' })
  const status = await child.exited
  if (status !== 0) throw new Error(`${command[0]} exited with status ${status}`)
}
