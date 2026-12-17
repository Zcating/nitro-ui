import { common } from '@kit.AbilityKit'
import { util } from '@kit.ArkTS'
import { NitroHermesRuntime } from 'nitro-hermes-ohos'

/** Every log line of the spike contains this marker, so it can be found in `hilog`. */
const MARKER: string = 'NITRO_UI_HARMONY_SPIKE'

/**
 * The minimal OpenHarmony host for the Static Hermes spike.
 *
 * It loads the JavaScript bundle, runs it inside Hermes, and turns the view tree that
 * the React reconciler produced into real ArkUI components.
 */
@Entry
@Component
struct Index {
  @State private status: string = 'starting Hermes...'
  @State private lines: string[] = []

  aboutToAppear(): void {
    this.runSpike()
  }

  private async runSpike(): Promise<void> {
    try {
      const context = this.getUIContext().getHostContext() as common.UIAbilityContext
      const bytes = await context.resourceManager.getRawFileContent('nitro-ui-harmony.js')
      const script = new util.TextDecoder('utf-8').decode(bytes)
      console.warn(`${MARKER}: evaluating ${script.length} bytes of JavaScript in Hermes`)

      // When the build linked a Static Hermes unit into the native module, the bundle
      // was already compiled ahead of time and only has to be started.
      let usedStaticFramework = false
      if (NitroHermesRuntime.hasStaticFramework()) {
        usedStaticFramework = true
        NitroHermesRuntime.evaluateStaticFramework()
        console.warn(`${MARKER}: started the Static Hermes unit`)
      } else {
        NitroHermesRuntime.evaluate(script)
      }

      const report: string = NitroHermesRuntime.evaluate('globalThis.__nitroReport')
      console.warn(`${MARKER}: report ${report}`)

      const tree: string = NitroHermesRuntime.getTree()
      console.warn(`${MARKER}: tree ${tree}`)

      this.lines = this.buildLines(report, tree)
      this.status = usedStaticFramework ? 'Hermes on HarmonyOS (Static Hermes AOT)' : 'Hermes on HarmonyOS (source)'
    } catch (error) {
      const message = `${error}`
      console.error(`${MARKER}: failed: ${message}`)
      this.status = `failed: ${message}`
    }
  }

  /** Turns the report and the view tree into the lines the page shows. */
  private buildLines(report: string, tree: string): string[] {
    const lines: string[] = []
    lines.push(`report: ${report}`)
    lines.push('view tree:')
    const entries: string[] = tree.split('\n')
    for (const entry of entries) {
      if (entry.length === 0) {
        continue
      }
      const parts: string[] = entry.split('|')
      const id: string = parts.length > 0 ? parts[0] : ''
      const type: string = parts.length > 1 ? parts[1] : ''
      const text: string = parts.length > 2 ? parts[2] : ''
      lines.push(`  #${id} <${type}> ${text}`)
    }
    return lines
  }

  build() {
    Column({ space: 8 }) {
      Text(this.status)
        .fontSize(20)
        .fontWeight(FontWeight.Bold)
      ForEach(this.lines, (line: string) => {
        Text(line)
          .fontSize(14)
      }, (line: string) => line)
    }
    .width('100%')
    .height('100%')
    .padding(16)
    .alignItems(HorizontalAlign.Start)
  }
}
