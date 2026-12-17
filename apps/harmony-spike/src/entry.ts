/**
 * The entry point of the JavaScript bundle that runs on the device.
 *
 * The bundle is evaluated by the Node-API glue inside Hermes. It installs the runtime
 * shims, renders the tree, and leaves the report in `globalThis.__nitroReport` so the
 * ArkTS side can read it.
 */

import './globals'
import { render } from './app'

const report = render()

// The report is stored as a JSON string, so ArkTS can read it with a second
// `evaluate('globalThis.__nitroReport')` call.
;(globalThis as unknown as { __nitroReport: string }).__nitroReport = JSON.stringify(report)

export { report }
