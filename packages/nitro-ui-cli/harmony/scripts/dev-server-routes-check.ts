#!/usr/bin/env bun
import { existsSync } from 'node:fs'
import http from 'node:http'
import { join, resolve } from 'node:path'
import { z } from 'zod'

type RouteResponse = {
  status: number
  contentType: string
  body: string
}

const connectedFrameSchema = z.object({
  type: z.literal('Connected'),
  clientId: z.string().min(1),
})

const symbolicateResponseSchema = z.object({
  message: z.string(),
  frames: z.array(z.unknown()),
})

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

async function firstSocketMessage(url: string): Promise<string> {
  const socket = new WebSocket(url)
  try {
    return await new Promise<string>((resolveMessage, rejectMessage) => {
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

async function main(): Promise<void> {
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
  let failed = false
  const failure = (message: string): void => {
    failed = true
    console.error(`FAIL: ${message}`)
  }

  try {
    await waitForDevServer(base, server)

    const client = await request(`${base}/client.js`)
    if (client.status !== 200) failure(describeResponse('GET /client.js', client, 'status 200'))
    if (!client.contentType.includes('javascript')) {
      failure(describeResponse('GET /client.js', client, 'a JavaScript content type'))
    }
    for (const marker of ['WebSocket', 'ready:app']) {
      if (!client.body.includes(marker)) {
        failure(`GET /client.js: expected the response to contain ${JSON.stringify(marker)}\n  body excerpt: ${excerpt(client.body)}`)
      }
    }
    console.log(`GET /client.js -> ${client.status} ${client.contentType}, ${client.body.length} bytes, JS markers present`)

    const app = await request(`${base}/app.js?platform=harmony`)
    if (app.status !== 200) failure(describeResponse('GET /app.js?platform=harmony', app, 'status 200'))
    if (!app.contentType.includes('javascript')) {
      failure(describeResponse('GET /app.js?platform=harmony', app, 'a JavaScript content type'))
    }
    for (const marker of ['Hello from HarmonyOS', 'Platform.OS is ']) {
      if (!app.body.includes(marker)) {
        failure(
          `GET /app.js?platform=harmony: expected the response to contain ${JSON.stringify(marker)}\n` +
            `  body excerpt: ${excerpt(app.body)}`,
        )
      }
    }
    for (const marker of ['Hello from iOS', 'Hello from Android']) {
      if (app.body.includes(marker)) {
        failure(
          `GET /app.js?platform=harmony: expected the response not to contain ${JSON.stringify(marker)}\n` +
            `  body excerpt: ${excerpt(app.body)}`,
        )
      }
    }
    console.log(
      `GET /app.js?platform=harmony -> ${app.status} ${app.contentType}, ${app.body.length} bytes, ` +
        'Hello from HarmonyOS and Platform.OS is present, no iOS/Android greeting',
    )

    const missingPlatform = await request(`${base}/app.js`)
    if (missingPlatform.status !== 400) {
      failure(describeResponse('GET /app.js', missingPlatform, 'status 400'))
    }
    if (!missingPlatform.body.includes('?platform=harmony')) {
      failure(
        `GET /app.js: expected the response to contain "?platform=harmony"\n` +
          `  status: ${missingPlatform.status}\n  body excerpt: ${excerpt(missingPlatform.body)}`,
      )
    }
    console.log(`GET /app.js -> ${missingPlatform.status} ${excerpt(missingPlatform.body)}`)

    const upgrade = await upgradeStatus(port, '/hmr?platform=harmony')
    if (upgrade !== 101) {
      failure(`GET /hmr?platform=harmony: expected a 101 WebSocket upgrade, got status ${upgrade}`)
    }
    const payload = await firstSocketMessage(`ws://localhost:${port}/hmr?platform=harmony`)
    let parsedFrame: unknown = undefined
    let frameIsJson = true
    try {
      parsedFrame = JSON.parse(payload)
    } catch (error) {
      frameIsJson = false
      failure(
        `GET /hmr?platform=harmony: expected a JSON frame (${error instanceof Error ? error.message : String(error)})\n` +
          `  body excerpt: ${excerpt(payload)}`,
      )
    }
    if (frameIsJson) {
      const connected = connectedFrameSchema.safeParse(parsedFrame)
      if (connected.success) {
        console.log(
          `GET /hmr?platform=harmony -> 101 upgrade, frame ${JSON.stringify(parsedFrame)}`,
        )
      } else {
        failure(
          `GET /hmr?platform=harmony: expected a Connected frame with a clientId, got ${JSON.stringify(parsedFrame)}: ` +
            connected.error.message,
        )
      }
    }

    const symbolicate = await request(`${base}/symbolicate`, {
      method: 'POST',
      body: 'Error: boom\n    at handler (/app.js:1:1)',
    })
    if (symbolicate.status !== 200) failure(describeResponse('POST /symbolicate', symbolicate, 'status 200'))
    if (!symbolicate.contentType.includes('application/json')) {
      failure(describeResponse('POST /symbolicate', symbolicate, 'a JSON content type'))
    }
    let parsedSymbolicate: unknown = undefined
    let symbolicateIsJson = true
    try {
      parsedSymbolicate = JSON.parse(symbolicate.body)
    } catch (error) {
      symbolicateIsJson = false
      failure(
        `POST /symbolicate: expected a JSON body (${error instanceof Error ? error.message : String(error)})\n` +
          `  status: ${symbolicate.status}\n  body excerpt: ${excerpt(symbolicate.body)}`,
      )
    }
    if (symbolicateIsJson) {
      const symbolic = symbolicateResponseSchema.safeParse(parsedSymbolicate)
      if (symbolic.success) {
        console.log(
          `POST /symbolicate -> ${symbolicate.status} ${symbolicate.contentType}, ` +
            `message=${JSON.stringify(symbolic.data.message)}, frames=${symbolic.data.frames.length}`,
        )
      } else {
        failure(
          `POST /symbolicate: expected a JSON object with a message and frames array: ${symbolic.error.message}\n` +
            `  body excerpt: ${excerpt(symbolicate.body)}`,
        )
      }
    }
  } finally {
    await stopDevServer(server)
    const [out, err] = await Promise.all([stdout, stderr])
    if (out.length > 0 || err.length > 0) {
      console.log(`dev server stdout:\n${out}\ndev server stderr:\n${err}`)
    }
  }

  if (failed) {
    console.error('FAIL: harmony dev server routes check')
    process.exit(1)
  }
  console.log('PASS: harmony dev server routes check')
}

await main()
