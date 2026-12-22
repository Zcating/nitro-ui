/**
 * The JavaScript half of the OpenHarmony spike.
 *
 * It runs a real React reconciler inside Hermes and drives a tiny host config whose
 * operations are forwarded to the native side through the `__nitroHost` object that the
 * Node-API glue installs with JSI. Every host operation is therefore a JSI round trip
 * from JavaScript into C++.
 */

import React from 'react'
import createReconciler from 'react-reconciler'
import { DefaultEventPriority } from 'react-reconciler/constants'

import { getHost } from './host'

let currentUpdatePriority = DefaultEventPriority

/** Reads the text out of a host element's props, the way nitro-ui's `Text` does. */
function textOf(props: Record<string, unknown>): string {
  const children = props.children
  if (typeof children === 'string') return children
  if (Array.isArray(children)) {
    return children.filter((child) => typeof child === 'string').join('')
  }
  return ''
}

const HostConfig = {
  supportsMutation: true,
  supportsPersistence: false,
  supportsHydration: false,
  supportsMicrotasks: true,
  isPrimaryRenderer: true,
  noTimeout: -1,

  createInstance(type: string, props: Record<string, unknown>): number {
    return getHost().createNode(type, textOf(props), 0)
  },

  createTextInstance(text: string): number {
    return getHost().createNode('Text', text, 0)
  },

  shouldSetTextContent(type: string): boolean {
    return type === 'Text'
  },

  resetTextContent(): void {
    // The text lives on the node itself, so there is nothing to reset.
  },

  commitTextUpdate(instance: number, _oldText: string, newText: string): void {
    getHost().setText(instance, newText)
  },

  commitMount(instance: number, _type: string, props: Record<string, unknown>): void {
    const text = textOf(props)
    if (text.length > 0) getHost().setText(instance, text)
  },

  commitUpdate(): void {
    // The spike only renders once, so there is nothing to update.
  },

  appendInitialChild(parent: number, child: number): void {
    getHost().appendChild(parent, child)
  },

  appendChild(parent: number, child: number): void {
    getHost().appendChild(parent, child)
  },

  appendChildToContainer(container: number, child: number): void {
    getHost().appendChild(container, child)
  },

  insertBefore(): void {},
  insertInContainerBefore(): void {},
  removeChild(): void {},
  removeChildFromContainer(): void {},
  detachDeletedInstance(): void {},
  clearContainer(): void {},
  hideInstance(): void {},
  unhideInstance(): void {},

  prepareForCommit(): null {
    return null
  },

  resetAfterCommit(): void {},

  finalizeInitialChildren(): boolean {
    return false
  },

  getRootHostContext(): Record<string, never> {
    return {}
  },

  getChildHostContext(parentHostContext: Record<string, never>): Record<string, never> {
    return parentHostContext
  },

  getPublicInstance(instance: number): number {
    return instance
  },

  preparePortalMount(): void {},

  scheduleTimeout(callback: () => void, delay?: number): number {
    return globalThis.setTimeout(callback, delay) as unknown as number
  },

  cancelTimeout(id: number): void {
    globalThis.clearTimeout(id)
  },

  setCurrentUpdatePriority(priority: number): void {
    currentUpdatePriority = priority
  },

  getCurrentUpdatePriority(): number {
    return currentUpdatePriority
  },

  resolveUpdatePriority(): number {
    return currentUpdatePriority
  },

  scheduleMicrotask(callback: () => void): void {
    globalThis.queueMicrotask(callback)
  },

  shouldAttemptEagerTransition(): boolean {
    return false
  },

  trackSchedulerEvent(): void {},
  resolveEventTimeStamp(): number {
    return 0
  },
  resolveEventType(): string | null {
    return null
  },
  requestPostPaintCallback(): void {},

  maySuspendCommit(): boolean {
    return false
  },
  preloadInstance(): boolean {
    return false
  },
  startSuspendingCommit(): void {},
  suspendInstance(): void {},
  suspendOnActiveViewTransition(): void {},
  waitForCommitToBeReady(): null {
    return null
  },

  getInstanceFromNode(): null {
    return null
  },
  beforeActiveInstanceBlur(): void {},
  afterActiveInstanceBlur(): void {},
  prepareScopeUpdate(): void {},
  getInstanceFromScope(): null {
    return null
  },

  resetFormInstance(): void {},
  NotPendingTransition: null,
  HostTransitionContext: {
    $$typeof: Symbol.for('react.context'),
    Provider: null,
    Consumer: null,
    _currentValue: null,
    _currentValue2: null,
    _threadCount: 0,
  },
} as never

const reconciler = createReconciler(HostConfig)

/** The view tree the JavaScript side renders. */
function App(): React.ReactElement {
  return React.createElement(
    'View',
    null,
    React.createElement('Text', null, 'Hello from Hermes on HarmonyOS'),
    React.createElement('Text', null, 'Static Hermes AOT works on OpenHarmony'),
  )
}

/** The result of the spike, handed back to ArkTS. */
export interface SpikeReport {
  /** The value `__nitroHost.add(20, 22)` returned. A JSI round trip. */
  sum: number
  /** The value `__nitroHost.multiply(sum, 2)` returned. A JSI round trip. */
  product: number
  /** The id of the root container node. */
  container: number
}

/**
 * Renders the tree and returns a short report.
 *
 * The report contains the result of a JSI round trip (JavaScript calling a C++ function
 * and getting the return value back) so the ArkTS side can show it next to the rendered
 * text.
 */
export function render(): SpikeReport {
  const host = getHost()

  // A plain JSI round trip: JavaScript calls a C++ function and reads the result.
  const sum = host.add(20, 22)
  const product = host.multiply(sum, 2)

  const container = host.createNode('Root', '', 0)
  const fail = (error: unknown) => {
    throw error
  }
  const root = reconciler.createContainer(
    container,
    1,
    null,
    false,
    false,
    'nitro-ui-harmony',
    fail,
    fail,
    fail,
    () => {},
    null,
  )
  reconciler.updateContainerSync(React.createElement(App), root, null, null)
  reconciler.flushSyncWork()
  reconciler.flushPassiveEffects()

  host.log(`jsi round trip: 20 + 22 = ${sum}, ${sum} * 2 = ${product}`)
  return { sum, product, container }
}
