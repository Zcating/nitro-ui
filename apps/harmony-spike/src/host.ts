/**
 * The native operations that the OpenHarmony Node-API glue installs into Hermes.
 *
 * The glue (`packages/nitro-hermes/harmony/src/NitroHermesNapi.cpp`) creates every one
 * of them with `jsi::Function::createFromHostFunction`, so calling them from JavaScript
 * is a real JSI round trip into C++.
 */
export interface HostBridge {
  /** Adds two numbers in C++ and returns the sum. */
  add(left: number, right: number): number
  /** Multiplies two numbers in C++ and returns the product. */
  multiply(left: number, right: number): number
  /** Creates a view node and returns its id. */
  createNode(type: string, text: string, parent: number): number
  /** Appends a view node to another view node. */
  appendChild(parent: number, child: number): void
  /** Sets the text of a view node. */
  setText(node: number, text: string): void
  /** Writes a message to the device log. */
  log(message: string): void
}

interface NitroGlobal {
  __nitroHost: HostBridge
}

/** Returns the native host object. It is installed before the first script runs. */
export function getHost(): HostBridge {
  return (globalThis as unknown as NitroGlobal).__nitroHost
}
