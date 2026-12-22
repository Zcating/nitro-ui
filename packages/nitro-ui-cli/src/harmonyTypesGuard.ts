import { existsSync, readdirSync, readFileSync } from 'node:fs'
import { join, relative } from 'node:path'

// Nitrogen's HarmonyOS target emits a value struct field for `HybridObject`
// properties as `std::shared_ptr<...::Hybrid<Name>Spec>` but does not include
// or forward declare the concrete spec header in `<Module>Types.hpp`, so the
// native build fails with "no member named 'Hybrid<Name>Spec'". The same header
// also lacks a Node-API `toNapi` overload for returning such a field. Fail early
// with an actionable error instead of a raw compiler error.
// TODO: Remove this guard once nitrogen's HarmonyOS target supports HybridObject
// struct properties (https://github.com/Zcating/nitro/issues/2,
// packages/nitrogen/src/syntax/harmony/HarmonyTypes.ts and
// packages/nitrogen/src/autolinking/harmony/createHarmonyAutolinking.ts in
// https://github.com/Zcating/nitro/pull/3).
const hybridObjectField = /std::shared_ptr<[^>\n]*::Hybrid\w+Spec>/g

export function assertHarmonyValueTypesSupported(frameworkDirectory: string): void {
  const packagesDirectory = join(frameworkDirectory, '..')
  if (existsSync(packagesDirectory) === false) return
  for (const entry of readdirSync(packagesDirectory, { withFileTypes: true })) {
    if (entry.isDirectory() === false) continue
    const generatedDirectory = join(packagesDirectory, entry.name, 'nitrogen/generated/harmony/c++')
    if (existsSync(generatedDirectory) === false) continue
    for (const file of readdirSync(generatedDirectory)) {
      if (file.endsWith('Types.hpp') === false || file === 'NitroHarmonyTypes.hpp') continue
      const path = join(generatedDirectory, file)
      const contents = readFileSync(path, 'utf8')
      const match = hybridObjectField.exec(contents)
      hybridObjectField.lastIndex = 0
      if (match === null) continue
      const line = contents.slice(0, match.index).split('\n').length
      throw new Error(
        `HarmonyOS cannot represent a struct property whose type is a HybridObject: found '${match[0]}' in ` +
          `${relative(packagesDirectory, path)}:${line}. Return or accept the HybridObject directly, or use a value struct ` +
          `instead (https://github.com/Zcating/nitro/issues/2).`,
      )
    }
  }
}
