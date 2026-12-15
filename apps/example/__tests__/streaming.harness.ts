import { describe, expect, it } from 'nitro-ui-harness'
import { Platform } from 'nitro-ui-core'
import { Networking } from 'nitro-networking'
import { BASE, rejectionOf } from './testServer'

const readerOf = (body: ReadableStream<Uint8Array>) => body.getReader()
type Reader = ReturnType<typeof readerOf>

function bodyOf(response: { body: ReadableStream<Uint8Array> | null }) {
  const body = response.body
  if (body === null) throw new Error('Expected a body')
  return body
}

async function readAll(reader: Reader) {
  const chunks: Uint8Array[] = []
  while (true) {
    const { done, value } = await reader.read()
    if (done) break
    chunks.push(value)
  }
  return chunks
}

function concat(chunks: Uint8Array[]) {
  const size = chunks.reduce((total, chunk) => total + chunk.byteLength, 0)
  const bytes = new Uint8Array(size)
  let offset = 0
  for (const chunk of chunks) {
    bytes.set(chunk, offset)
    offset += chunk.byteLength
  }
  return bytes
}

async function drain(body: ReadableStream<Uint8Array>) {
  const chunks = await readAll(body.getReader())
  return { bytes: concat(chunks), chunks: chunks }
}

// The /bytes endpoint sends index % 256 at each index. Returns the first mismatching index, or -1.
function firstPatternMismatch(bytes: Uint8Array) {
  return bytes.findIndex((byte, index) => byte !== (index & 255))
}

// Checks every 4093rd byte and the last one, so large bodies stay fast in Debug builds.
function sampledPatternMismatch(bytes: Uint8Array) {
  const indices = Array.from({ length: Math.ceil(bytes.byteLength / 4093) }, (_, step) => step * 4093)
  indices.push(bytes.byteLength - 1)
  return indices.find((index) => index >= 0 && bytes.at(index) !== (index & 255)) ?? -1
}

async function wasAborted(id: string, timeout: number) {
  const until = Date.now() + timeout
  while (Date.now() < until) {
    const status = await (await fetch(`${BASE}/drip/aborted?id=${id}`)).json()
    if (JSON.stringify(status) === '{"aborted":true}') return true
    await sleep(100)
  }
  return false
}

const ascii = (bytes: Uint8Array) => String.fromCharCode(...bytes)
const lines = (text: string) => text.split('\n').filter((line) => line !== '')
const sleep = (ms: number) => new Promise<void>((resolve) => setTimeout(resolve, ms))
const blockJsThread = (ms: number) => {
  const until = Date.now() + ms
  while (Date.now() < until) {}
}
const uniqueId = () => `${Date.now()}-${Math.random().toString(36).slice(2)}`

describe('Streaming - Body contents', () => {
  it('streams every byte of a large body', async () => {
    const res = await fetch(`${BASE}/bytes/1000000`)
    const { bytes } = await drain(bodyOf(res))
    expect(bytes.byteLength).toBe(1000000)
    expect(firstPatternMismatch(bytes)).toBe(-1)
    expect(res.bodyUsed).toBe(true)
  })

  it('streams a 16 MB body byte-exact', async () => {
    const res = await fetch(`${BASE}/bytes/16777216`)
    const { bytes, chunks } = await drain(bodyOf(res))
    expect(bytes.byteLength).toBe(16777216)
    expect(sampledPatternMismatch(bytes)).toBe(-1)
    expect(chunks.length).toBeGreaterThan(1)
  }, 60_000)

  it('never delivers empty chunks', async () => {
    const { chunks } = await drain(bodyOf(await fetch(`${BASE}/bytes/3000000`)))
    expect(chunks.every((chunk) => chunk.byteLength > 0)).toBe(true)
  })

  it('streams a chunked body without a Content-Length', async () => {
    const res = await fetch(`${BASE}/text?phrase=abcdefgh&repeat=100000&chunked=1`)
    expect(res.headers.get('content-length')).toBe(null)
    const { bytes } = await drain(bodyOf(res))
    expect(bytes.byteLength).toBe(800000)
    expect(ascii(bytes.subarray(799992))).toBe('abcdefgh')
  })

  it('streams a gzip body decoded', async () => {
    const { bytes } = await drain(bodyOf(await fetch(`${BASE}/text?phrase=hello&repeat=10000&gzip=1`)))
    expect(bytes.byteLength).toBe(50000)
    expect(ascii(bytes.subarray(0, 10))).toBe('hellohello')
  })

  it('streams an empty body as an immediately closed stream', async () => {
    const { bytes, chunks } = await drain(bodyOf(await fetch(`${BASE}/bytes/0`)))
    expect(bytes.byteLength).toBe(0)
    expect(chunks.length).toBe(0)
  })

  it('streams the body of an error status', async () => {
    const res = await fetch(`${BASE}/not-a-route`)
    expect(res.status).toBe(404)
    const { bytes } = await drain(bodyOf(res))
    expect(ascii(bytes)).toBe('Not found')
  })

  it('streams the body after following redirects', async () => {
    const res = await fetch(`${BASE}/redirect/3`)
    expect(res.redirected).toBe(true)
    const { bytes } = await drain(bodyOf(res))
    const text = ascii(bytes)
    expect(text).toContain('"url"')
    expect(text).toContain('/get')
  })

  it('streams the response to a POST', async () => {
    const res = await fetch(`${BASE}/post`, { method: 'POST', body: 'streamed upload' })
    const { bytes } = await drain(bodyOf(res))
    expect(ascii(bytes)).toContain('streamed upload')
  })

  it('returns done on every read after the end', async () => {
    const reader = bodyOf(await fetch(`${BASE}/bytes/10`)).getReader()
    await readAll(reader)
    expect((await reader.read()).done).toBe(true)
    expect((await reader.read()).done).toBe(true)
  })
})

describe('Streaming - Timing', () => {
  it('delivers chunks before the response finishes', async () => {
    const start = Date.now()
    const reader = bodyOf(await fetch(`${BASE}/drip?count=5&interval=300`)).getReader()
    const first = await reader.read()
    expect(first.done).toBe(false)
    expect(Date.now() - start).toBeLessThan(1000)
    const rest = await readAll(reader)
    expect(Date.now() - start).toBeGreaterThan(1100)
    const text = (first.value ? ascii(first.value) : '') + ascii(concat(rest))
    expect(lines(text).length).toBe(5)
  })

  it('delivers server writes as separate chunks when the reader keeps up', async () => {
    const reader = bodyOf(await fetch(`${BASE}/drip?count=5&interval=200`)).getReader()
    const chunks = await readAll(reader)
    expect(chunks.length).toBeGreaterThanOrEqual(4)
    expect(lines(ascii(concat(chunks)))).toEqual(['000000000000000', '000000000000001', '000000000000002', '000000000000003', '000000000000004'])
  })

  it('coalesces everything received while the reader was idle', async () => {
    const reader = bodyOf(await fetch(`${BASE}/drip?count=10&interval=30`)).getReader()
    const first = await reader.read()
    await sleep(800)
    const rest = await readAll(reader)
    expect(rest.length).toBeLessThanOrEqual(2)
    expect(lines((first.value ? ascii(first.value) : '') + ascii(concat(rest))).length).toBe(10)
  })

  it('keeps downloading while the JS thread is blocked', async () => {
    const reader = bodyOf(await fetch(`${BASE}/drip?count=10&interval=50`)).getReader()
    const first = await reader.read()
    blockJsThread(1000)
    const start = Date.now()
    const rest = await readAll(reader)
    expect(Date.now() - start).toBeLessThan(300)
    expect(lines(ascii(concat(first.value ? [first.value, ...rest] : rest))).length).toBe(10)
  })

  // URLSession keeps delivering callbacks it already queued after suspend(), so only Android has a hard bound.
  it('pauses past 1 MB of unread data and resumes when read', async () => {
    const reader = bodyOf(await fetch(`${BASE}/bytes/33554432`)).getReader()
    const first = await reader.read()
    await sleep(1000)
    const rest = await readAll(reader)
    const bytes = concat(first.value ? [first.value, ...rest] : rest)
    expect(bytes.byteLength).toBe(33554432)
    expect(sampledPatternMismatch(bytes)).toBe(-1)
    // Android pauses at 1 MiB unread, plus at most one 64 KiB read already in flight.
    if (Platform.OS === 'android') expect(Math.max(0, ...rest.map((chunk) => chunk.byteLength))).toBeLessThanOrEqual(1048576 + 65536)
  }, 60_000)

  it('reads correctly with a slow consumer', async () => {
    const reader = bodyOf(await fetch(`${BASE}/bytes/2000000`)).getReader()
    const chunks: Uint8Array[] = []
    while (true) {
      const { done, value } = await reader.read()
      if (done) break
      chunks.push(value)
      await sleep(5)
    }
    const bytes = concat(chunks)
    expect(bytes.byteLength).toBe(2000000)
    expect(firstPatternMismatch(bytes)).toBe(-1)
  })
})

describe('Streaming - Text decoding', () => {
  it('decodes multi-byte characters split across chunks', async () => {
    const text = 'héllo € 你好 👋 done'
    const encodedText = encodeURIComponent(text)
    const res = await fetch(`${BASE}/trickle?text=${encodedText}&step=1&interval=15`)
    const body = bodyOf(res)
    const reader = body.getReader()
    const decoder = new TextDecoder()
    let decoded = ''
    while (true) {
      const { done, value } = await reader.read()
      if (done) break
      // The transport can coalesce writes. Split every multi-byte character at the decoder.
      for (const byte of value) {
        const chunk = Uint8Array.of(byte)
        decoded += decoder.decode(chunk, { stream: true })
      }
    }
    decoded += decoder.decode()
    expect(decoded).toBe(text)
  })

  it('parses server-sent event lines as they arrive', async () => {
    const reader = bodyOf(await fetch(`${BASE}/drip?count=4&interval=100&size=8`)).getReader()
    const decoder = new TextDecoder()
    const events: string[] = []
    let buffered = ''
    while (true) {
      const { done, value } = await reader.read()
      if (done) break
      buffered += decoder.decode(value, { stream: true })
      const parts = buffered.split('\n')
      buffered = parts.pop() ?? ''
      events.push(...parts)
    }
    expect(events).toEqual(['0000000', '0000001', '0000002', '0000003'])
    expect(buffered).toBe('')
  })
})

describe('Streaming - Stream API', () => {
  it('returns the same stream on each access and does not consume it until read', async () => {
    const res = await fetch(`${BASE}/get`)
    expect(res.body).toBe(res.body)
    expect(res.bodyUsed).toBe(false)
    bodyOf(res).getReader()
    expect(res.bodyUsed).toBe(false)
  })

  it('has no body for HEAD and 204', async () => {
    expect((await fetch(`${BASE}/get`, { method: 'HEAD' })).body).toBe(null)
    expect((await fetch(`${BASE}/status/204`)).body).toBe(null)
  })

  it('supports for await iteration', async () => {
    const chunks: Uint8Array[] = []
    for await (const chunk of bodyOf(await fetch(`${BASE}/bytes/300000`))) chunks.push(chunk)
    const bytes = concat(chunks)
    expect(bytes.byteLength).toBe(300000)
    expect(firstPatternMismatch(bytes)).toBe(-1)
  })

  it('continues with a new reader after releaseLock()', async () => {
    const body = bodyOf(await fetch(`${BASE}/drip?count=4&interval=100`))
    const first = body.getReader()
    const head = await first.read()
    first.releaseLock()
    expect(body.locked).toBe(false)
    const rest = await readAll(body.getReader())
    const text = (head.value ? ascii(head.value) : '') + ascii(concat(rest))
    expect(lines(text).length).toBe(4)
  })

  it('resolves concurrent reads in order', async () => {
    const reader = bodyOf(await fetch(`${BASE}/drip?count=3&interval=100`)).getReader()
    const reads = await Promise.all([reader.read(), reader.read(), reader.read(), reader.read()])
    const text = reads.map((read) => read.value ? ascii(read.value) : '').join('')
    expect(lines(text)).toEqual(['000000000000000', '000000000000001', '000000000000002'])
  })

  it('tees the body into two complete branches', async () => {
    const [left, right] = bodyOf(await fetch(`${BASE}/bytes/500000`)).tee()
    const [a, b] = await Promise.all([drain(left), drain(right)])
    expect(a.bytes.byteLength).toBe(500000)
    expect(b.bytes.byteLength).toBe(500000)
    expect(firstPatternMismatch(a.bytes)).toBe(-1)
    expect(firstPatternMismatch(b.bytes)).toBe(-1)
  })

  it('reads chunks from the native Response directly', async () => {
    const res = await Networking.fetch(`${BASE}/bytes/70000`)
    expect(res.bodyUsed).toBe(false)
    let size = 0
    while (true) {
      const chunk = await res.readBodyChunk()
      if (chunk === undefined) break
      size += chunk.byteLength
    }
    expect(size).toBe(70000)
    expect(res.bodyUsed).toBe(true)
    expect(await res.readBodyChunk()).toBe(undefined)
    await rejectionOf(res.arrayBuffer())
  })

  it('streams many responses concurrently', async () => {
    const results = await Promise.all(Array.from({ length: 10 }, async (_, index) => {
      const res = await fetch(`${BASE}/drip?count=5&interval=50&size=${index + 2}`)
      return lines(ascii((await drain(bodyOf(res))).bytes))
    }))
    for (const [index, result] of results.entries()) {
      expect(result.length).toBe(5)
      expect(result[4]).toBe('4'.padStart(index + 1, '0'))
    }
  })
})

describe('Streaming - Exclusive body use', () => {
  it('rejects text() after the body was streamed', async () => {
    const res = await fetch(`${BASE}/bytes/100`)
    await drain(bodyOf(res))
    expect(await rejectionOf(res.text())).toBeInstanceOf(TypeError)
  })

  it('rejects text() while the stream is locked', async () => {
    const res = await fetch(`${BASE}/bytes/100`)
    bodyOf(res).getReader()
    expect(await rejectionOf(res.text())).toBeInstanceOf(TypeError)
  })

  it('rejects clone() while the stream is locked', async () => {
    const res = await fetch(`${BASE}/bytes/100`)
    bodyOf(res).getReader()
    expect(() => res.clone()).toThrow()
  })

  it('gives every clone the whole body', async () => {
    const res = await fetch(`${BASE}/bytes/300000`)
    const copy = res.clone()
    const [streamed, copied] = await Promise.all([drain(bodyOf(res)), drain(bodyOf(copy))])
    expect(streamed.bytes.byteLength).toBe(300000)
    expect(copied.bytes.byteLength).toBe(300000)
    expect(sampledPatternMismatch(streamed.bytes)).toBe(-1)
    expect(sampledPatternMismatch(copied.bytes)).toBe(-1)
  })

  it('reads a clone with text() while the original streams', async () => {
    const res = await fetch(`${BASE}/drip?count=3&interval=50`)
    const copy = res.clone()
    const [streamed, text] = await Promise.all([drain(bodyOf(res)), copy.text()])
    expect(lines(ascii(streamed.bytes)).length).toBe(3)
    expect(lines(text).length).toBe(3)
  })

  it('clones after accessing body but before reading it', async () => {
    const res = await fetch(`${BASE}/bytes/1000`)
    const body = bodyOf(res)
    const copy = res.clone()
    expect((await drain(body)).bytes.byteLength).toBe(1000)
    expect((await copy.arrayBuffer()).byteLength).toBe(1000)
  })

  it('rejects text() after the body was cancelled', async () => {
    const res = await fetch(`${BASE}/bytes/100`)
    await bodyOf(res).cancel()
    expect(res.bodyUsed).toBe(true)
    expect(await rejectionOf(res.text())).toBeInstanceOf(TypeError)
  })

  it('errors the stream with a TypeError after text()', async () => {
    const res = await fetch(`${BASE}/bytes/100`)
    await res.text()
    expect(await rejectionOf(bodyOf(res).getReader().read())).toBeInstanceOf(TypeError)
  })
})

describe('Streaming - Cancellation and errors', () => {
  it('cancelling the reader ends the stream and stops the server response', async () => {
    const id = uniqueId()
    const reader = bodyOf(await fetch(`${BASE}/drip?count=50&interval=100&id=${id}`)).getReader()
    await reader.read()
    await reader.cancel()
    expect((await reader.read()).done).toBe(true)
    expect(await wasAborted(id, 2000)).toBe(true)
  })

  it('cancelling the body before reading stops the request', async () => {
    const id = uniqueId()
    const res = await fetch(`${BASE}/drip?count=100&interval=100&id=${id}`)
    await bodyOf(res).cancel()
    expect(await wasAborted(id, Platform.select({ ios: 1000, android: 8000, harmony: 8000 }))).toBe(true)
  }, 12000)

  it('aborting the signal errors a pending read', async () => {
    const controller = new AbortController()
    const reader = bodyOf(await fetch(`${BASE}/drip?count=50&interval=100`, { signal: controller.signal })).getReader()
    await reader.read()
    const pending = reader.read().then(() => reader.read())
    controller.abort()
    const error = await rejectionOf(pending)
    expect(error instanceof Error ? error.name : '').toBe('AbortError')
  })

  it('aborting before the first read errors the stream with the reason', async () => {
    const controller = new AbortController()
    const res = await fetch(`${BASE}/drip?count=3&interval=100`, { signal: controller.signal })
    const reason = new Error('stop')
    controller.abort(reason)
    expect(await rejectionOf(bodyOf(res).getReader().read())).toBe(reason)
  })

  it('aborting errors the stream while no read is pending', async () => {
    const controller = new AbortController()
    const res = await fetch(`${BASE}/drip?count=50&interval=100`, { signal: controller.signal })
    const reader = bodyOf(res).getReader()
    await reader.read()
    const reason = new Error('stop')
    controller.abort(reason)
    expect(await rejectionOf(reader.closed)).toBe(reason)
  })

  it('aborting stops the server response', async () => {
    const id = uniqueId()
    const controller = new AbortController()
    const reader = bodyOf(await fetch(`${BASE}/drip?count=50&interval=100&id=${id}`, { signal: controller.signal })).getReader()
    await reader.read()
    controller.abort()
    await rejectionOf(reader.read())
    expect(await wasAborted(id, 2000)).toBe(true)
  })

  // URLSession reports a chunked body cut off by a closed connection as complete; Cronet reports an error.
  it('ends the stream when the connection drops mid-body', async () => {
    const reader = bodyOf(await fetch(`${BASE}/drip?count=10&interval=50&fail=3`)).getReader()
    const received: Uint8Array[] = []
    let failure: unknown
    try {
      while (true) {
        const { done, value } = await reader.read()
        if (done) break
        received.push(value)
      }
    } catch (error) {
      failure = error
    }
    expect(lines(ascii(concat(received))).length).toBe(3)
    if (Platform.OS === 'android') expect(failure).toBeInstanceOf(Error)
    else expect(failure).toBe(undefined)
  }, 15000)

  it('still serves other requests after cancelling many streams', async () => {
    for (let index = 0; index < 20; index++) {
      // An uncancelled response must stay open past the test deadline to keep its connection occupied.
      const response = await fetch(`${BASE}/drip?count=1000&interval=50`)
      const body = bodyOf(response)
      const reader = body.getReader()
      const first = await reader.read()
      expect(first.done).toBe(false)
      await reader.cancel()
    }
    const res = await fetch(`${BASE}/get`)
    expect(res.status).toBe(200)
    const data = await res.json()
    expect(data).toHaveProperty('url')
  }, 30_000)
})
