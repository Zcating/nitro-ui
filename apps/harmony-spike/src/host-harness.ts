/**
 * Runs the spike's JavaScript on the build machine.
 *
 * The native host object is replaced with a stub that records the operations, so the
 * reconciler wiring can be verified without building for a device. Run it with:
 *
 *   bun run apps/harmony-spike/src/host-harness.ts
 */

import { render } from './app'

interface StubNode {
  id: number
  type: string
  text: string
  children: number[]
}

const nodes = new Map<number, StubNode>()
let nextId = 1

function createNode(type: string, text: string, parent: number): number {
  const id = nextId++
  nodes.set(id, { id, type, text, children: [] })
  if (parent !== 0) nodes.get(parent)?.children.push(id)
  return id
}

const stub = {
  add: (left: number, right: number) => left + right,
  multiply: (left: number, right: number) => left * right,
  createNode,
  appendChild: (parent: number, child: number) => {
    nodes.get(parent)?.children.push(child)
  },
  setText: (node: number, text: string) => {
    const entry = nodes.get(node)
    if (entry != null) entry.text = text
  },
  log: (message: string) => {
    console.log(`[js] ${message}`)
  },
}

;(globalThis as unknown as { __nitroHost: typeof stub }).__nitroHost = stub

const report = render()
console.log('report:', JSON.stringify(report))
console.log('tree:', JSON.stringify([...nodes.values()], undefined, 2))
