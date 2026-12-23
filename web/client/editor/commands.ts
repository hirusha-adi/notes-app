import {EditorView, keymap} from "@codemirror/view"
import {defaultKeymap, historyKeymap, indentLess, indentMore, insertTab} from "@codemirror/commands"
import {deleteMarkupBackward, insertNewlineContinueMarkupCommand} from "@codemirror/lang-markdown"

function wrap(token: string) {
  return (view: EditorView) => {
    const {state} = view
    const {from, to} = state.selection.main
    const len = token.length
    const unwrap = from >= len && state.sliceDoc(from - len, from) === token &&
      state.sliceDoc(to, to + len) === token
    const shift = unwrap ? -len : len
    const contents = state.sliceDoc(from, to)
    const changes = unwrap
      ? {from: from - len, to: to + len, insert: contents}
      : {from, to, insert: token + contents + token}
    view.dispatch({changes, selection: {anchor: from + shift, head: to + shift}, scrollIntoView: true})
    return true
  }
}

function link(view: EditorView) {
  const {from, to} = view.state.selection.main
  const insert = "[" + (view.state.sliceDoc(from, to) || "link") + "]()"
  view.dispatch({changes: {from, to, insert}, selection: {anchor: from + insert.length - 1}})
  return true
}

const item = /^(\s*)(?:[-+*]|\d+[.)])\s+/
function toggleTask(view: EditorView) {
  const line = view.state.doc.lineAt(view.state.selection.main.head)
  const prefix = item.exec(line.text)
  const from = line.from + (prefix?.[0].length ?? line.text.match(/^\s*/)![0].length)
  const marker = view.state.sliceDoc(from, from + 3)
  if (/^\[[xX ]\]$/.test(marker))
    view.dispatch({changes: {from: from + 1, to: from + 2, insert: marker[1] === " " ? "x" : " "}})
  else view.dispatch({changes: {from, insert: prefix ? "[ ] " : "- [ ] "}})
  return true
}

export function commands(plain: boolean, continueLists: boolean) {
  return keymap.of([
    {key: "Mod-b", run: wrap("**")},
    {key: "Mod-i", run: wrap("*")},
    {key: "Mod-Shift-x", run: wrap("~~")},
    {key: "Mod-k", run: link},
    {key: "Mod-Enter", run: toggleTask},
    {key: "Tab", run: view => {
      const selected = view.state.selection.main
      const list = !plain && item.test(view.state.doc.lineAt(selected.head).text)
      return !selected.empty || list ? indentMore(view) : insertTab(view)
    }},
    {key: "Shift-Tab", run: indentLess},
    ...(!plain && continueLists ? [
      {key: "Enter", run: insertNewlineContinueMarkupCommand({nonTightLists: false})},
      {key: "Backspace", run: deleteMarkupBackward}
    ] : []),
    ...historyKeymap,
    ...defaultKeymap.filter(binding => !["Mod-f", "Mod-k"].includes(binding.key ?? ""))
  ])
}
