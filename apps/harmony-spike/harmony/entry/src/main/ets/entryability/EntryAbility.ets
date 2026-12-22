import { AbilityConstant, UIAbility, Want } from '@kit.AbilityKit'
import { window } from '@kit.ArkUI'

/** Every log line of the spike contains this marker, so it can be found in `hilog`. */
const MARKER: string = 'NITRO_UI_HARMONY_SPIKE'

export default class EntryAbility extends UIAbility {
  onCreate(want: Want, launchParam: AbilityConstant.LaunchParam): void {
    console.warn(`${MARKER}: EntryAbility created`)
  }

  onWindowStageCreate(windowStage: window.WindowStage): void {
    windowStage.loadContent('pages/Index', (error) => {
      if (error.code) {
        console.error(`${MARKER}: loadContent failed: ${error.code} ${error.message}`)
        return
      }
      console.warn(`${MARKER}: content loaded`)
    })
  }

  onDestroy(): void {
    console.warn(`${MARKER}: EntryAbility destroyed`)
  }
}
