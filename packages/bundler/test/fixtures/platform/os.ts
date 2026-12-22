import { Platform } from 'nitro-ui-core'
import { androidValue } from './android'
import { harmonyValue } from './harmony'
import { iosValue } from './ios'

export const value = Platform.OS === 'ios' ? iosValue : Platform.OS === 'android' ? androidValue : harmonyValue
