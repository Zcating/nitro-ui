import { Platform } from 'nitro-ui-core'
import { registerApp, Text } from 'nitro-ui-renderer'

function Greeting({ name }: { name: string }) {
  const label = name.toUpperCase()
  return <Text>{Platform.select({ ios: Platform.select({ ios: label, android: 'inner', harmony: 'inner harmony' }), android: label, harmony: label })}</Text>
}

registerApp(() => <Greeting name="Nitro" />)
