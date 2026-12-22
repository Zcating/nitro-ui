import { Platform } from 'nitro-ui-core'
import { registerApp, Text } from 'nitro-ui-renderer'

function Greeting({ name }: { name: string }) {
  return Platform.select({
    ios: <Text>{`ios-greeting ${name.toUpperCase()}`}</Text>,
    android: <Text>{`android-greeting ${name.toLowerCase()}`}</Text>,
    harmony: <Text>{`harmony-greeting ${name}`}</Text>,
  })
}

registerApp(() => <Greeting name="Nitro" />)
