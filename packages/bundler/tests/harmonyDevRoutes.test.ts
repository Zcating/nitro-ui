import { expect, test } from 'bun:test'
import { existsSync } from 'node:fs'
import http from 'node:http'
import { join, resolve } from 'node:path'

type RouteResponse = {
  status: number
  contentType: string
  body: string
}

function findRepositoryRoot(): string {
  let directory = resolve(import.meta.dir)
  for (;;) {
    if (
      existsSync(join(directory, 'packages/nitro-ui-cli/src/cli.ts')) &&
      existsSync(join(directory, 'apps/example/app.json'))
    ) {
      return directory
    }
    const parent = resolve(directory, '..')
    if (parent === directory) throw new Error(`Could not find the repository root above ${import.meta.dir}.`)
    directory = parent
  }
}

async function freePort(): Promise<number> {
  const probe = Bun.serve({ port: 0, fetch: () => new Response('') })
  const port = probe.port
  await probe.stop(true)
  if (port === undefined) throw new Error('Could not reserve a local port for the dev server.')
  return port
}

function excerpt(body: string): string {
  const preview = body.slice(0, 240).replace(/\s+/g, ' ')
  return JSON.stringify(body.length > 240 ? `${preview}...` : preview)
}

function describeResponse(label: string, response: RouteResponse, expected: string): string {
  return (
    `${label}: expected ${expected}, got status ${response.status}` +
    ` (content-type: ${response.contentType || 'none'})\n  body excerpt: ${excerpt(response.body)}`
  )
}

function expectContains(label: string, response: RouteResponse, value: string): void {
  if (response.body.includes(value)) return
  throw new Error(
    `${label}: expected the response to contain ${JSON.stringify(value)}\n` +
      `  status: ${response.status}\n  body excerpt: ${excerpt(response.body)}`,
  )
}

function expectNotContains(label: string, response: RouteResponse, value: string): void {
  if (response.body.includes(value) === false) return
  throw new Error(
    `${label}: expected the response not to contain ${JSON.stringify(value)}\n` +
      `  status: ${response.status}\n  body excerpt: ${excerpt(response.body)}`,
  )
}

async function request(url: string, init?: RequestInit): Promise<RouteResponse> {
  const response = await fetch(url, init)
  return {
    status: response.status,
    contentType: response.headers.get('content-type') ?? '',
    body: await response.text(),
  }
}

async function waitForDevServer(base: string, server: ReturnType<typeof Bun.spawn>): Promise<void> {
  const deadline = Date.now() + 60000
  let lastError = 'no response'
  while (Date.now() < deadline) {
    if (server.exitCode !== null) {
      throw new Error(`The dev server exited with status ${server.exitCode} before it accepted requests.`)
    }
    try {
      const response = await fetch(`${base}/client.js`, { signal: AbortSignal.timeout(2000) })
      if (response.status === 200) {
        await response.text()
        return
      }
      lastError = `status ${response.status}`
      await response.text()
    } catch (error) {
      lastError = error instanceof Error ? error.message : String(error)
    }
    await Bun.sleep(250)
  }
  throw new Error(`The dev server at ${base} did not become ready: ${lastError}`)
}

function upgradeStatus(port: number, path: string): Promise<number> {
  return new Promise((resolveStatus, reject) => {
    const request = http.request({
      host: '127.0.0.1',
      port: port,
      path: path,
      headers: {
        Connection: 'Upgrade',
        Upgrade: 'websocket',
        'Sec-WebSocket-Key': 'dGhlIHNhbXBsZSBub25jZQ==',
        'Sec-WebSocket-Version': '13',
      },
    })
    request.on('upgrade', (response, socket) => {
      socket.destroy()
      resolveStatus(response.statusCode ?? 0)
    })
    request.on('response', (response) => {
      response.resume()
      resolveStatus(response.statusCode ?? 0)
    })
    request.on('error', (error) => reject(error))
    request.end()
  })
}

async function connectedMessage(url: string): Promise<unknown> {
  const socket = new WebSocket(url)
  try {
    const payload = await new Promise<string>((resolveMessage, rejectMessage) => {
      const timeout = setTimeout(() => rejectMessage(new Error(`Timed out waiting for a message on ${url}.`)), 20000)
      socket.addEventListener('message', (event) => {
        clearTimeout(timeout)
        resolveMessage(String(event.data))
      })
      socket.addEventListener('error', () => {
        clearTimeout(timeout)
        rejectMessage(new Error(`The WebSocket handshake for ${url} failed.`))
      })
    })
    return JSON.parse(payload) as unknown
  } finally {
    socket.close()
  }
}

async function stopProcessTree(pid: number): Promise<void> {
  const listed = Bun.spawnSync(['pgrep', '-P', String(pid)])
  const children = listed.stdout
    .toString()
    .trim()
    .split(/\s+/)
    .filter((value) => value.length > 0)
  for (const child of children) await stopProcessTree(Number(child))
  try {
    process.kill(pid, 'SIGTERM')
  } catch {
    // The process already exited.
  }
}

async function stopDevServer(server: ReturnType<typeof Bun.spawn>): Promise<void> {
  await stopProcessTree(server.pid)
  const exited = await Promise.race([
    server.exited.then(() => true),
    Bun.sleep(5000).then(() => false),
  ])
  if (exited === false) {
    try {
      process.kill(server.pid, 'SIGKILL')
    } catch {
      // The process exited between the check and the signal.
    }
    await server.exited
  }
}

test('harmony dev server serves the dev routes', async () => {
  const root = findRepositoryRoot()
  const port = await freePort()
  const server = Bun.spawn(
    [
      process.execPath,
      'run',
      'packages/nitro-ui-cli/src/cli.ts',
      'start',
      '--root',
      'apps/example',
      '--platform',
      'harmony',
    ],
    {
      cwd: root,
      env: { ...process.env, NITRO_DEV_SERVER_URL: `http://localhost:${port}` },
      stdin: 'ignore',
      stdout: 'pipe',
      stderr: 'pipe',
    },
  )
  const stdout = new Response(server.stdout).text()
  const stderr = new Response(server.stderr).text()
  const base = `http://localhost:${port}`
  try {
    await waitForDevServer(base, server)

    const client = await request(`${base}/client.js`)
    expect(
      client.status,
      describeResponse('GET /client.js', client, 'status 200'),
    ).toBe(200)
    expect(
      client.contentType,
      describeResponse('GET /client.js', client, 'a JavaScript content type'),
    ).toContain('javascript')
    expectContains('GET /client.js', client, 'WebSocket')
    expectContains('GET /client.js', client, 'ready:app')
    console.log(`GET /client.js -> ${client.status} ${client.contentType}, ${client.body.length} bytes, JS markers present`)

    const app = await request(`${base}/app.js?platform=harmony`)
    expect(
      app.status,
      describeResponse('GET /app.js?platform=harmony', app, 'status 200'),
    ).toBe(200)
    expect(
      app.contentType,
      describeResponse('GET /app.js?platform=harmony', app, 'a JavaScript content type'),
    ).toContain('javascript')
    expectContains('GET /app.js?platform=harmony', app, 'Hello from HarmonyOS')
    expectContains('GET /app.js?platform=harmony', app, 'Platform.OS is ')
    expectNotContains('GET /app.js?platform=harmony', app, 'Hello from iOS')
    expectNotContains('GET /app.js?platform=harmony', app, 'Hello from Android')
    console.log(
      `GET /app.js?platform=harmony -> ${app.status} ${app.contentType}, ${app.body.length} bytes, ` +
        'Hello from HarmonyOS and Platform.OS is present, no iOS/Android greeting',
    )

    const missingPlatform = await request(`${base}/app.js`)
    expect(
      missingPlatform.status,
      describeResponse('GET /app.js', missingPlatform, 'status 400'),
    ).toBe(400)
    expectContains('GET /app.js', missingPlatform, '?platform=harmony')
    console.log(
      `GET /app.js -> ${missingPlatform.status} ${excerpt(missingPlatform.body)}`,
    )

    const upgrade = await upgradeStatus(port, '/hmr?platform=harmony')
    expect(upgrade, `GET /hmr?platform=harmony: expected a 101 WebSocket upgrade, got status ${upgrade}`).toBe(101)
    const frame = await connectedMessage(`ws://localhost:${port}/hmr?platform=harmony`)
    const connected = frame as { type?: unknown; clientId?: unknown }
    expect(typeof frame).toBe('object')
    expect(
      connected.type,
      `GET /hmr?platform=harmony: expected a Connected frame, got ${JSON.stringify(frame)}`,
    ).toBe('Connected')
    expect(typeof connected.clientId).toBe('string')
    expect((connected.clientId as string).length).toBeGreaterThan(0)
    console.log(`GET /hmr?platform=harmony -> 101 upgrade, frame ${JSON.stringify(frame)}`)

    const symbolicate = await request(`${base}/symbolicate`, {
      method: 'POST',
      body: 'Error: boom\n    at handler (/app.js:1:1)',
    })
    expect(
      symbolicate.status,
      describeResponse('POST /symbolicate', symbolicate, 'status 200'),
    ).toBe(200)
    expect(
      symbolicate.contentType,
      describeResponse('POST /symbolicate', symbolicate, 'a JSON content type'),
    ).toContain('application/json')
    const symbolicBody = JSON.parse(symbolicate.body) as { message?: unknown; frames?: unknown }
    expect(
      typeof symbolicBody.message,
      describeResponse('POST /symbolicate', symbolicate, 'a JSON object with a message'),
    ).toBe('string')
    expect(
      Array.isArray(symbolicBody.frames),
      describeResponse('POST /symbolicate', symbolicate, 'a JSON object with a frames array'),
    ).toBe(true)
    console.log(
      `POST /symbolicate -> ${symbolicate.status} ${symbolicate.contentType}, ` +
        `message=${JSON.stringify(symbolicBody.message)}, frames=${(symbolicBody.frames as unknown[]).length}`,
    )
  } finally {
    await stopDevServer(server)
    const [out, err] = await Promise.all([stdout, stderr])
    if (out.length > 0 || err.length > 0) {
      console.log(`dev server stdout:\n${out}\ndev server stderr:\n${err}`)
    }
  }
}, 120000)
