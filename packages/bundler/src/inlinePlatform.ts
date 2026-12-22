import { ScopeTracker, walk } from 'oxc-walker'
import { RolldownMagicString, type Plugin } from 'rolldown'
import type { ESTree } from 'rolldown/utils'

export type BundlePlatform = 'ios' | 'android' | 'harmony'

// Replaces `Platform.OS` with `platform`, and `Platform.select({ ios: a, android: b, harmony: c })` with the value for `platform`, so the bundle leaves out the other values.
export function inlinePlatform(platform: BundlePlatform): Plugin {
  return {
    name: 'inline-platform',
    transform: {
      filter: { code: 'nitro-ui-core', moduleType: ['js', 'jsx', 'ts', 'tsx'] },
      handler(code, _id, meta) {
        const program = this.parse(code, { lang: meta.moduleType as 'js' | 'jsx' | 'ts' | 'tsx' })
        const names = new Set<string>()
        for (const statement of program.body) {
          if (statement.type !== 'ImportDeclaration' || statement.source.value !== 'nitro-ui-core') continue
          for (const specifier of statement.specifiers) {
            if (specifier.type === 'ImportSpecifier' && specifier.imported.type === 'Identifier' && specifier.imported.name === 'Platform') {
              names.add(specifier.local.name)
            }
          }
        }
        if (names.size === 0) return null

        const context = this
        const output = new RolldownMagicString(code)
        const scopes = new ScopeTracker({ preserveExitedScopes: true })
        // Where statements in a list start. A replacement there starts with `(`, which joins it to a previous line without a semicolon.
        const statementStarts = new Set<number>()
        // The first walk collects every declaration, so a `var` or function declared later already counts.
        walk(program, {
          scopeTracker: scopes,
          enter(node, parent) {
            if (node.type === 'ExpressionStatement' && parent !== null && statementLists.has(parent.type)) statementStarts.add(node.start)
          },
        })
        scopes.freeze()
        // A parameter or variable with the same name hides the import.
        const isPlatform = (node: ESTree.MemberExpression['object']) => node.type === 'Identifier' && names.has(node.name) && scopes.getDeclaration(node.name)?.type === 'Import'
        let selectDepth = 0
        walk(program, {
          scopeTracker: scopes,
          enter(node) {
            if (node.type === 'MemberExpression') {
              if (node.computed || !isPlatform(node.object)) return
              if (node.property.type !== 'Identifier' || node.property.name !== 'OS') return
              if (selectDepth > 0) context.error('Platform.OS can\'t be used inside Platform.select. Use the value for each platform instead.', node.start)
              output.overwrite(node.start, node.end, JSON.stringify(platform))
            } else if (node.type === 'CallExpression' && isSelectCall(node, isPlatform)) {
              if (selectDepth > 0) context.error('Platform.select calls can\'t be nested. Use a single Platform.select instead.', node.start)
              selectDepth++
            }
          },
          // Runs after the values are visited, so nested calls fail the build before this replaces the outer call.
          leave(node) {
            if (node.type !== 'CallExpression' || !isSelectCall(node, isPlatform)) return
            selectDepth--
            const values = node.arguments[0]
            if (node.arguments.length !== 1 || values?.type !== 'ObjectExpression') return
            for (const property of values.properties) {
              if (property.type !== 'Property' || property.computed || property.kind !== 'init' || property.method) return
            }
            const match = values.properties.find(property => property.type === 'Property' && propertyName(property.key) === platform)
            if (match === undefined || match.type !== 'Property') return
            const separator = statementStarts.has(node.start) ? ';' : ''
            output.overwrite(node.start, node.end, `${separator}(${code.slice(match.value.start, match.value.end)})`)
          },
        })
        if (!output.hasChanged()) return null
        return { code: output }
      },
    },
  }
}

// Nodes whose statements run one after another, so an extra `;` between them is an empty statement.
const statementLists = new Set(['Program', 'BlockStatement', 'StaticBlock', 'SwitchCase', 'TSModuleBlock'])

function isSelectCall(node: ESTree.CallExpression, isPlatform: (node: ESTree.MemberExpression['object']) => boolean) {
  const callee = node.callee
  if (callee.type !== 'MemberExpression' || callee.computed || !isPlatform(callee.object)) return false
  return callee.property.type === 'Identifier' && callee.property.name === 'select'
}

function propertyName(key: ESTree.PropertyKey) {
  if (key.type === 'Identifier') return key.name
  if (key.type === 'Literal' && typeof key.value === 'string') return key.value
  return undefined
}
