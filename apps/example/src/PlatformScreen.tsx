import { Platform } from 'nitro-ui-core'
import { View } from 'nitro-ui-renderer'
import { Text } from './Text'

export function PlatformScreen() {
  const greeting = Platform.select({ ios: 'Hello from iOS', android: 'Hello from Android', harmony: 'Hello from HarmonyOS' })
  const color = Platform.select({ ios: 0x007affff, android: 0x3ddc84ff, harmony: 0x0a59f7ff })

  return (
    <View layout={{ flex: 1, justifyContent: 'center', alignItems: 'center', padding: 20 }}>
      <View style={{ background: color, cornerRadius: 12 }} layout={{ width: 120, height: 120, marginBottom: 16 }} />
      <Text fontSize={22}>{greeting}</Text>
      <Text fontSize={14} color="gray" layout={{ marginTop: 8 }}>{`Platform.OS is ${Platform.OS}`}</Text>
    </View>
  )
}
