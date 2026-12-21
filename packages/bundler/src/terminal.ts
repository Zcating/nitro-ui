import { stdin } from 'node:process'
import { emitKeypressEvents, type Key } from 'node:readline'
import { buildAndOpenAndroid, openAndroid } from './android/open'
import { buildIOS, lastIOSBuild, type IOSProject } from './ios/build'
import { installIOS, openIOS } from './ios/open'
import { devServerURL } from './config'

export function startTerminal(
  entry: string,
  ios: IOSProject | undefined,
  actions: { reload(): void; toggleDevMenu(): void; close(): Promise<void> },
) {
  const controller = new AbortController()
  let building = false

  function help() {
    const iosKeys = ios === undefined
      ? ''
      : '  i        Build and open iOS\n  shift+i  Open iOS without building\n'
    console.log(`
                         __           _ __
   ________  ____ ______/ /_   ____  (_) /__________
  / ___/ _ \\/ __ \`/ ___/ __/  / __ \\/ / __/ ___/ __ \\
 / /  /  __/ /_/ / /__/ /_   / / / / / /_/ /  / /_/ /
/_/   \\___/\\__,_/\\___/\\__/  /_/ /_/_/\\__/_/   \\____/

  › NitroUI waiting on ${devServerURL}

${iosKeys}  a        Build and open Android
  shift+a  Open Android without building
  r        Reload apps
  m        Toggle dev menu
  c        Clear terminal
  ?        Show help
  q        Quit (or Ctrl+C)
`)
  }

  // Quit stops the build and log readers, then restores terminal input.
  async function stop() {
    if (controller.signal.aborted === true) return
    controller.abort()
    stdin.off('keypress', onKey)
    if (stdin.isTTY === true) stdin.setRawMode(false)
    stdin.pause()
    await actions.close()
    process.exit(0)
  }

  async function onKey(text: string, key: Key) {
    if (text === 'q' || (key.ctrl === true && key.name === 'c')) return stop()
    if (text === 'c') console.clear()
    if (text === '?' || text === 'c') return help()
    if (text === 'r') {
      actions.reload()
      console.log('Reload requested.')
    }
    if (text === 'm' || text === 'M') return actions.toggleDevMenu()
    if (['i', 'I', 'a', 'A'].includes(text) === false || building === true) return
    if (ios === undefined && (text === 'i' || text === 'I')) return
    building = true
    try {
      if (text === 'i' && ios !== undefined) {
        const build = await buildIOS(entry, ios, controller.signal)
        await installIOS(build, controller.signal)
        await openIOS(build, controller.signal)
      } else if (text === 'I' && ios !== undefined) await openIOS(await lastIOSBuild(entry, ios, controller.signal), controller.signal)
      else if (text === 'a') await buildAndOpenAndroid(entry, controller.signal)
      else if (text === 'A') await openAndroid(entry, controller.signal)
    } catch (error) {
      if (controller.signal.aborted === false) console.error(error)
    } finally {
      building = false
    }
  }

  if (stdin.isTTY === true) {
    emitKeypressEvents(stdin)
    stdin.setRawMode(true)
    stdin.on('keypress', onKey)
    stdin.resume()
  }
  process.once('SIGINT', stop)
  process.once('SIGTERM', stop)
  help()
}
