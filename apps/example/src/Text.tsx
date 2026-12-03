import { Text as RendererText, useColorScheme, type TextProps } from 'nitro-ui-renderer'

/** Text that is black in light mode and white in dark mode, unless `color` is set. */
export function Text({ color, ...props }: TextProps) {
  const colorScheme = useColorScheme()
  const defaultColor = colorScheme === 'dark' ? 'white' : 'black'
  return <RendererText {...props} color={color ?? defaultColor} />
}
