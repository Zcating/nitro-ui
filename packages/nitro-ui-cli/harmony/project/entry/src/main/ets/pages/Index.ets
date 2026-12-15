@Entry
@Component
struct Index {
  build() {
    Column({ space: 8 }) {
      Text('NitroUI')
        .fontSize(28)
        .fontWeight(FontWeight.Bold)
      Text('The HarmonyOS project is ready. The JavaScript runtime and ArkUI renderer are not wired up yet.')
        .fontSize(14)
    }
    .width('100%')
    .height('100%')
    .padding(16)
    .alignItems(HorizontalAlign.Start)
  }
}
