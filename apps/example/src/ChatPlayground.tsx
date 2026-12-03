import { createContext, useCallback, useContext, useEffect, useMemo, useRef, useState, type PropsWithChildren } from 'react'
import { Preview, SharedElement, useNavigation, useRoute, type StackNavigationProp } from 'nitro-ui-navigation'
import { isLiquidGlassSupported, LiquidGlassView } from 'nitro-ui-glass'
import { Image, ScrollView, ScrollViewContent, TapGestureRecognizer, TextInput, View, useColorScheme, useKeyboardInset, useSafeAreaInsets, type ScrollViewRef, type TextInputRef } from 'nitro-ui-renderer'
import type { Image as LoadedImage } from 'nitro-ui-renderer/hybrids'
import { Text } from './Text'
import lakePhoto from './assets/images/chat-lake.jpg'
import trailPhoto from './assets/images/chat-trail.jpg'

const photos = { lake: lakePhoto, trail: trailPhoto }
type PhotoId = keyof typeof photos

type Message = {
  id: string
  from: 'them' | 'me'
  text: string
  time: string
  photo?: PhotoId
}

interface Conversation {
  id: string
  name: string
  initials: string
  color: string
  unread: number
  messages: readonly Message[]
}

const conversations: readonly Conversation[] = [
  {
    id: 'weekend', name: 'Weekend plans', initials: 'WP', color: '#565DD8', unread: 3,
    messages: [
      { id: '1', from: 'them', text: 'Saturday still good for everyone?', time: '09:12' },
      { id: '2', from: 'me', text: 'Yes! I can drive. Meet at the usual coffee shop?', time: '09:15' },
      { id: '3', from: 'them', text: 'Perfect. I checked the trail yesterday. The first stretch is pretty gentle.', time: '09:17', photo: 'trail' },
      { id: '4', from: 'me', text: 'That looks great. How long do you think the whole loop will take?', time: '09:19' },
      { id: '5', from: 'them', text: 'Two hours, maybe three if we stop for lunch.', time: '09:21' },
      { id: '6', from: 'me', text: 'Let’s bring sandwiches and take our time.', time: '09:23' },
      { id: '7', from: 'them', text: 'Here’s the spot I was telling you about.', time: '09:38', photo: 'lake' },
      { id: '8', from: 'them', text: 'There’s a bench just around the bend.', time: '09:39' },
      { id: '9', from: 'them', text: 'See you at 8:30!', time: '09:41' },
    ],
  },
  { id: 'maya', name: 'Maya Chen', initials: 'MC', color: '#A94373', unread: 1, messages: [
    { id: '1', from: 'me', text: 'Did you get a chance to look at the prints?', time: 'Yesterday' },
    { id: '2', from: 'them', text: 'The matte paper looks great. I’ll bring a sample on Friday.', time: '09:14' },
  ] },
  { id: 'studio', name: 'Studio crew', initials: 'SC', color: '#28766F', unread: 0, messages: [
    { id: '1', from: 'them', text: 'The meeting moved to 11:30. Same room.', time: '08:57' },
    { id: '2', from: 'me', text: 'Thanks, I updated my calendar.', time: '09:02' },
  ] },
  { id: 'alex', name: 'Alex Rivera', initials: 'AR', color: '#AD633B', unread: 0, messages: [
    { id: '1', from: 'them', text: 'I left your book at the front desk.', time: 'Yesterday' },
  ] },
  { id: 'garden', name: 'Garden club', initials: 'GC', color: '#547640', unread: 2, messages: [
    { id: '1', from: 'them', text: 'The seed swap is this Sunday.', time: 'Yesterday' },
    { id: '2', from: 'them', text: 'Does anyone have room for a few tomato seedlings?', time: 'Yesterday' },
  ] },
  { id: 'noor', name: 'Noor Patel', initials: 'NP', color: '#8852A3', unread: 0, messages: [
    { id: '1', from: 'them', text: 'Coffee next week? I’m around Tuesday.', time: 'Mon' },
  ] },
  { id: 'family', name: 'Family', initials: 'F', color: '#B35447', unread: 0, messages: [
    { id: '1', from: 'them', text: 'Dinner is at six. Bring a sweater!', time: 'Mon' },
  ] },
  { id: 'sunday', name: 'Sunday ride', initials: 'SR', color: '#2D73A0', unread: 1, messages: [
    { id: '1', from: 'them', text: 'Here’s the route for this weekend.', time: 'Sun', photo: 'trail' },
  ] },
  { id: 'lena', name: 'Lena Brooks', initials: 'LB', color: '#8E6951', unread: 0, messages: [
    { id: '1', from: 'them', text: 'Thank you! I’ll pick it up tomorrow.', time: 'Sat' },
  ] },
]

interface ConversationState {
  read?: boolean
  muted?: boolean
  sent?: readonly Message[]
}

interface ChatState {
  byId: Readonly<Record<string, ConversationState>>
  images: Readonly<Partial<Record<PhotoId, LoadedImage>>>
  markRead(id: string): void
  toggleMute(id: string): void
  send(id: string, text: string): void
}

const ChatContext = createContext<ChatState | null>(null)

export type ChatRoutes = {
  Chats: undefined
  Chat: { chatId: string }
  ChatPhoto: { photoId: PhotoId; sharedElementId: string }
}

export function getConversation(id: string) {
  return conversations.find((conversation) => conversation.id === id)
}

export function ChatPlaygroundProvider({ children }: PropsWithChildren) {
  const [byId, setById] = useState<ChatState['byId']>({})
  const [images, setImages] = useState<ChatState['images']>({})
  const nextMessage = useRef(0)

  useEffect(() => {
    let active = true
    void Promise.all([photos.lake.loadImage(), photos.trail.loadImage()]).then(
      ([lake, trail]) => { if (active) setImages({ lake: lake, trail: trail }) },
      () => {},
    )
    return () => { active = false }
  }, [])

  const markRead = useCallback((id: string) => {
    setById((current) => current[id]?.read === true
      ? current
      : { ...current, [id]: { ...current[id], read: true } })
  }, [])
  const toggleMute = useCallback((id: string) => {
    setById((current) => ({ ...current, [id]: { ...current[id], muted: current[id]?.muted !== true } }))
  }, [])
  const send = useCallback((id: string, text: string) => {
    const time = new Intl.DateTimeFormat(undefined, { hour: 'numeric', minute: '2-digit' }).format(new Date())
    const message: Message = { id: `sent-${nextMessage.current++}`, from: 'me', text: text, time: time }
    setById((current) => ({
      ...current,
      [id]: { ...current[id], sent: [...(current[id]?.sent ?? []), message] },
    }))
  }, [])
  const state = useMemo((): ChatState => ({
    byId: byId, images: images, markRead: markRead, toggleMute: toggleMute, send: send,
  }), [byId, images, markRead, toggleMute, send])
  return <ChatContext.Provider value={state}>{children}</ChatContext.Provider>
}

function useChatState() {
  const state = useContext(ChatContext)
  if (state === null) throw new Error('Chat screens require ChatPlaygroundProvider.')
  return state
}

function useColors() {
  return useColorScheme() === 'dark'
    ? { background: '#10151F', card: '#1C2637', line: '#2B3649', muted: '#B1BDCE' }
    : { background: '#F3F5FA', card: '#FFFFFF', line: '#DFE4EC', muted: '#56657B' }
}

function useTap(onTap?: () => void) {
  return useMemo(() => {
    if (onTap === undefined) return undefined
    const gesture = new TapGestureRecognizer()
    gesture.onTap = onTap
    return [gesture]
  }, [onTap])
}

export function ChatListScreen() {
  const { byId } = useChatState()
  const colors = useColors()
  const insets = useSafeAreaInsets()
  const navigation = useNavigation<StackNavigationProp<ChatRoutes, 'Chats'>>()

  return (
    <View layout={{ flex: 1 }} style={{ background: colors.background }}>
      <ScrollView contentInsetAdjustmentBehavior="never" showsHorizontalScrollIndicator={false}>
        <ScrollViewContent layout={{ paddingTop: insets.top + 16, paddingHorizontal: 18, paddingBottom: insets.bottom + 24 }}>
          <View layout={{ overflow: 'hidden' }} style={{ background: colors.card, cornerRadius: 22 }}>
            {conversations.map((conversation) => (
              <ChatRow
                key={conversation.id}
                conversation={conversation}
                state={byId[conversation.id]}
                open={() => navigation.push('Chat', { chatId: conversation.id })}
              />
            ))}
          </View>
        </ScrollViewContent>
      </ScrollView>
    </View>
  )
}

function ChatRow({ conversation, state, open }: { conversation: Conversation; state?: ConversationState; open(): void }) {
  const colors = useColors()
  const tap = useTap(open)
  const last = state?.sent?.at(-1) ?? conversation.messages.at(-1)
  const unread = state?.read ? 0 : conversation.unread
  return (
    <Preview.LongPress screen="Chat" params={{ chatId: conversation.id }} gestureRecognizers={tap} style={{ background: colors.card }}>
      <View layout={{ flexDirection: 'row', alignItems: 'center', columnGap: 12, paddingHorizontal: 13, paddingVertical: 11, borderWidth: 0.5 }} style={{ borderColor: colors.line }}>
        <View layout={{ width: 48, height: 48, justifyContent: 'center', alignItems: 'center' }} style={{ background: conversation.color, cornerRadius: 24 }}>
          <Text color="white" fontSize={15} fontWeight="bold">{conversation.initials}</Text>
        </View>
        <View layout={{ flex: 1, rowGap: 4 }}>
          <Text fontSize={16} fontWeight="semibold">{conversation.name}</Text>
          <Text color={colors.muted} fontSize={13} numberOfLines={1}>{last?.text}</Text>
        </View>
        <View layout={{ alignItems: 'flex-end', rowGap: 6 }}>
          <Text color={colors.muted} fontSize={11}>{last?.time}</Text>
          {unread > 0 && (
            <View layout={{ minWidth: 21, height: 21, paddingHorizontal: 5, justifyContent: 'center', alignItems: 'center' }} style={{ background: '#4759D5', cornerRadius: 11 }}>
              <Text color="white" fontSize={11} fontWeight="bold">{String(unread)}</Text>
            </View>
          )}
          {state?.muted && <Text color={colors.muted} fontSize={10}>Muted</Text>}
        </View>
      </View>
    </Preview.LongPress>
  )
}

export function useChatPreviewMenu() {
  const { byId, toggleMute } = useChatState()
  return (chatId: string) => (
    <Preview.Menu>
      <Preview.Menu.Action
        icon={<Text fontSize={16}>{byId[chatId]?.muted ? '🔔' : '🔕'}</Text>}
        onPress={() => toggleMute(chatId)}
      >
        {byId[chatId]?.muted ? 'Unmute' : 'Mute'}
      </Preview.Menu.Action>
    </Preview.Menu>
  )
}

export function ChatPreview() {
  const { params } = useRoute<{ key: string; name: 'Chat'; params: ChatRoutes['Chat'] }>()
  const conversation = getConversation(params.chatId)
  const colors = useColors()
  if (conversation === undefined) return null
  return (
    <View layout={{ flex: 1 }} style={{ background: colors.background }}>
      <View layout={{ paddingHorizontal: 16, paddingVertical: 12 }} style={{ background: colors.card }}>
        <Text fontSize={17} fontWeight="bold">{conversation.name}</Text>
      </View>
      <ChatMessages conversation={conversation} />
    </View>
  )
}

export function ChatScreen({ route }: { route: { params: ChatRoutes['Chat'] } }) {
  const { chatId } = route.params
  const { markRead, send } = useChatState()
  const navigation = useNavigation<StackNavigationProp<ChatRoutes, 'Chat'>>()
  const insets = useSafeAreaInsets()
  const keyboardInset = useKeyboardInset()
  const colors = useColors()
  const conversation = getConversation(chatId)

  useEffect(() => { markRead(chatId) }, [chatId, markRead])
  if (conversation === undefined) return null

  return (
    <View layout={{ flex: 1, paddingTop: insets.top, paddingBottom: insets.bottom + keyboardInset }} style={{ background: colors.background }}>
      <ChatMessages
        conversation={conversation}
        keyboardInset={keyboardInset}
        openPhoto={(photoId, sharedElementId) => navigation.push('ChatPhoto', { photoId: photoId, sharedElementId: sharedElementId })}
      />
      <Composer send={(text) => send(chatId, text)} />
    </View>
  )
}

function ChatMessages({ conversation, keyboardInset = 0, openPhoto }: {
  conversation: Conversation
  keyboardInset?: number
  openPhoto?: (photoId: PhotoId, sharedElementId: string) => void
}) {
  const { byId } = useChatState()
  const colors = useColors()
  const scroll = useRef<ScrollViewRef>(null)
  const messages = [...conversation.messages, ...(byId[conversation.id]?.sent ?? [])]

  useEffect(() => {
    const frame = requestAnimationFrame(() => scroll.current?.scrollTo({ y: 1_000_000 }))
    return () => cancelAnimationFrame(frame)
  }, [conversation.id, messages.length, keyboardInset])

  return (
    <ScrollView ref={scroll} contentInsetAdjustmentBehavior="never" showsHorizontalScrollIndicator={false}>
      <ScrollViewContent layout={{ paddingHorizontal: 14, paddingVertical: 16, rowGap: 10 }}>
        <Text color={colors.muted} fontSize={11} layout={{ alignSelf: 'center', marginBottom: 3 }}>Saturday, December 5</Text>
        {messages.map((message) => (
          <MessageBubble key={message.id} message={message} sharedElementId={`${conversation.id}-${message.id}`} openPhoto={openPhoto} />
        ))}
      </ScrollViewContent>
    </ScrollView>
  )
}

function MessageBubble({ message, sharedElementId, openPhoto }: {
  message: Message
  sharedElementId: string
  openPhoto?: (photoId: PhotoId, sharedElementId: string) => void
}) {
  const colors = useColors()
  const { images } = useChatState()
  const outgoing = message.from === 'me'
  const photo = message.photo
  const tap = useTap(photo !== undefined && openPhoto !== undefined ? () => openPhoto(photo, sharedElementId) : undefined)
  return (
    <View layout={{ alignSelf: outgoing ? 'flex-end' : 'flex-start', maxWidth: '83%', padding: 11, rowGap: 7 }} style={{
      background: outgoing ? { type: 'linear-gradient', colors: ['#5369E6', '#6554C6'], start: { x: 0, y: 0 }, end: { x: 1, y: 1 } } : colors.card,
      cornerRadius: 18,
    }}>
      {photo !== undefined && (
        <SharedElement id={sharedElementId} gestureRecognizers={tap} layout={{ width: 174, height: 116 }}>
          <Image
            image={images[photo] ?? photos[photo]}
            resizeMode="cover"
            layout={{ width: 174, height: 116, overflow: 'hidden' }}
            style={{ cornerRadius: 12 }}
          />
        </SharedElement>
      )}
      <Text fontSize={15} color={outgoing ? 'white' : undefined}>{message.text}</Text>
      <Text fontSize={10} color={outgoing ? '#EBE9FF' : colors.muted} layout={{ alignSelf: 'flex-end' }}>{message.time}</Text>
    </View>
  )
}

function Composer({ send }: { send(text: string): void }) {
  const colors = useColors()
  const [draft, setDraft] = useState('')
  const input = useRef<TextInputRef>(null)
  const tap = useTap(() => {
    const text = draft.trim()
    if (text.length === 0) return
    send(text)
    input.current?.setText('')
    setDraft('')
  })
  const Surface = isLiquidGlassSupported ? LiquidGlassView : View

  return (
    <Surface
      layout={{ flexDirection: 'row', alignItems: 'center', columnGap: 9, marginHorizontal: 9, marginVertical: 5, padding: 6 }}
      style={{ background: isLiquidGlassSupported ? undefined : colors.background, cornerRadius: 28 }}
    >
      <TextInput
        ref={input}
        placeholder="Message"
        onTextChanged={({ text }) => setDraft(text)}
        layout={{ flex: 1, minHeight: 42, paddingHorizontal: 14, paddingVertical: 10 }}
        style={{ background: colors.card, cornerRadius: 22 }}
      />
      <View gestureRecognizers={tap} layout={{ height: 42, paddingHorizontal: 16, justifyContent: 'center' }} style={{ background: draft.trim() ? '#495ED7' : '#606C91', cornerRadius: 22 }}>
        <Text color="white" fontWeight="semibold">Send</Text>
      </View>
    </Surface>
  )
}

export function ChatPhotoScreen({ route }: { route: { params: ChatRoutes['ChatPhoto'] } }) {
  const { photoId, sharedElementId } = route.params
  const { images } = useChatState()
  const insets = useSafeAreaInsets()
  const colors = useColors()
  return (
    <View layout={{ flex: 1, paddingTop: insets.top, paddingBottom: insets.bottom, justifyContent: 'center' }} style={{ background: colors.background }}>
      <SharedElement id={sharedElementId} layout={{ width: '100%', aspectRatio: 1.5 }}>
        <Image image={images[photoId] ?? photos[photoId]} layout={{ flex: 1 }} resizeMode="contain" />
      </SharedElement>
    </View>
  )
}
