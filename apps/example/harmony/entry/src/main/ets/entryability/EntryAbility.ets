import { AbilityConstant, UIAbility, Want } from '@kit.AbilityKit'
import { window } from '@kit.ArkUI'

const MARKER: string = 'NITRO_UI_HARMONY'

export default class EntryAbility extends UIAbility {
  onCreate(want: Want, launchParam: AbilityConstant.LaunchParam): void {
    console.warn(`${MARKER}: EntryAbility created`)
  }

  onWindowStageCreate(windowStage: window.WindowStage): void {
    try {
      windowStage.getMainWindowSync().setWindowLayoutFullScreen(true)
    } catch (error) {
      console.warn(`${MARKER}: fullscreen layout failed: ${error}`)
    }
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
