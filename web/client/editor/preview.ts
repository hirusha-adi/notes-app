import {HighlightStyle, syntaxHighlighting, syntaxTree} from "@codemirror/language"
import {Decoration, EditorView, ViewPlugin, WidgetType, type ViewUpdate} from "@codemirror/view"
import type {Range} from "@codemirror/state"
import {tags as t} from "@lezer/highlight"
import {parseImage} from "./references"

export const styles = syntaxHighlighting(HighlightStyle.define([
  {tag: [t.keyword, t.controlKeyword, t.modifier, t.operatorKeyword, t.meta], class: "ve-keyword"},
  {tag: [t.definition(t.variableName), t.function(t.variableName), t.propertyName, t.typeName], class: "ve-name"},
  {tag: [t.string, t.regexp], class: "ve-string"},
  {tag: [t.number, t.atom, t.bool, t.literal], class: "ve-number"},
  {tag: [t.comment, t.processingInstruction], class: "ve-muted"},
  {tag: [t.emphasis], class: "ve-em"},
  {tag: [t.strong], class: "ve-strong"},
  {tag: [t.strikethrough], class: "ve-strike"}
]))

class Marker extends WidgetType {
  constructor(readonly kind: "bullet" | "rule" | "task", readonly checked = false) { super() }
  eq(other: Marker) { return this.kind === other.kind && this.checked === other.checked }

  toDOM(view: EditorView) {
    if (this.kind !== "task") {
      const span = document.createElement("span")
      span.className = "ve-" + this.kind
      if (this.kind === "bullet") span.textContent = "•"
      return span
    }
    const box = document.createElement("input")
    box.type = "checkbox"
    box.className = "ve-task"
    box.checked = this.checked
    box.setAttribute("aria-label", "Toggle task")
    box.onmousedown = event => event.preventDefault()
    box.onchange = () => {
      const line = view.state.doc.lineAt(view.posAtDOM(box))
      const index = line.text.indexOf("[")
      if (index < 0) return
      const from = line.from + index + 1
      view.dispatch({changes: {from, to: from + 1, insert: box.checked ? "x" : " "}})
    }
    return box
  }
}

export function preview(live: boolean) {
  function decorate(view: EditorView) {
    const {state} = view
    const tree = syntaxTree(state)
    const decorations: Range<Decoration>[] = []
    const active = (pos: number) => {
      const line = state.doc.lineAt(pos)
      return !live || (view.hasFocus && state.selection.ranges.some(r => r.from <= line.to && r.to >= line.from))
    }
    const mark = (from: number, to: number, cls: string, target?: string) => {
      if (to > from) decorations.push(Decoration.mark({class: "ve-" + cls,
        attributes: target ? {"data-ve-link": target, title: "Ctrl+click to open " + target} : undefined
      }).range(from, to))
    }
    const hide = (from: number, to: number, widget?: Marker) => {
      if (to > from) decorations.push(Decoration.replace({widget}).range(from, to))
    }
    const marker = (from: number, to: number) =>
      active(from) ? mark(from, to, "muted") : hide(from, to)
    const lineStyle = (pos: number, cls: string) =>
      decorations.push(Decoration.line({class: "ve-" + cls}).range(state.doc.lineAt(pos).from))

    for (const {from, to} of view.visibleRanges) {
      const literal: [number, number][] = []
      tree.iterate({from, to, enter(node) {
        const {from: start, to: end, name} = node
        if (name === "FencedCode" || name === "CodeBlock") {
          literal.push([start, end])
          for (let i = state.doc.lineAt(Math.max(start, from)).from; i <= Math.min(end, to);) {
            lineStyle(i, "fence")
            i = state.doc.lineAt(i).to + 1
          }
          return false
        }
        if (name === "InlineCode") {
          literal.push([start, end])
          mark(start, end, "inline-code")
        } else if (/^(ATX|Setext)Heading/.test(name)) lineStyle(start, "h" + name.at(-1))
        else if (name === "HeaderMark" || name === "QuoteMark") {
          if (name === "QuoteMark") lineStyle(start, "quote")
          marker(start, end + (state.sliceDoc(end, end + 1) === " " ? 1 : 0))
        } else if (name === "CodeMark" || name === "EmphasisMark" || name === "StrikethroughMark")
          marker(start, end)
        else if (name === "HorizontalRule") {
          if (!active(start)) hide(start, end, new Marker("rule"))
          else mark(start, end, "muted")
        } else if (name === "ListMark") {
          const line = state.doc.lineAt(start)
          const item = line.text.slice(start - line.from).match(/^(?:[-+*]|\d+[.)])\s+(?:\[([xX ])\]\s+)?/)
          if (!item || active(start)) mark(start, end, "muted")
          else if (item[1]) {
            const done = item[1] !== " "
            hide(start, start + item[0].length, new Marker("task", done))
            if (done) mark(start + item[0].length, line.to, "strike")
          } else if (end === start + 1) hide(start, start + item[0].length, new Marker("bullet"))
          else mark(start, end, "muted")
        } else if (name === "Image") {
          literal.push([start, end])
          mark(start, end, "image-source")
          return false
        } else if (name === "Link" || name === "Autolink") {
          const url = node.node.getChild("URL")
          if (!url) return
          literal.push([start, end])
          mark(start, end, "link", state.sliceDoc(url.from, url.to).replace(/^<|>$/g, ""))
          const labelEnd = name === "Autolink" ? url.to : node.node.getChildren("LinkMark")[1]?.from
          if (labelEnd && labelEnd > start + 1 && state.doc.lineAt(start).to >= end) {
            marker(start, start + 1)
            marker(labelEnd, end)
          }
        }
      }})

      // Vesper extensions run only in prose. Ignore code, URLs and images
      // even when the opening fence or span lies above the viewport.
      let skip = 0
      for (let i = from; i <= to;) {
        const line = state.doc.lineAt(i)
        i = line.to + 1
        if (line.length > 16384) continue
        while (skip < literal.length && literal[skip][1] <= line.from) skip++
        const protectedLine = literal[skip]?.[0] <= line.from && literal[skip]?.[1] >= line.to
        if (live && !active(line.from) && line.text.includes("![") && parseImage(line.text)
            && !/^(FencedCode|CodeBlock)$/.test(tree.resolve(line.from, 1).name)
            && !tree.resolve(line.from, 1).node.parent?.type.is("FencedCode")) {
          lineStyle(line.from, "hidden-source")
          hide(line.from, line.to)
          continue
        }
        if (protectedLine) continue
        for (const token of line.text.matchAll(/(?<![!\\])\[\[([^\[\]|]+)(?:\|([^\[\]]*))?\]\]|(?<!\\)==([^=]+)==|(?<![\p{L}\p{N}_\\])#[\p{L}\p{N}\p{M}_.+/-]+/gu)) {
          const start = line.from + token.index, end = start + token[0].length
          while (skip < literal.length && literal[skip][1] <= start) skip++
          if (literal[skip]?.[0] < end) continue
          if (token[1]) {
            mark(start, end, "link", token[1].trim())
            marker(start, start + (token[2] ? 3 + token[1].length : 2))
            marker(end - 2, end)
          } else if (token[3]) {
            mark(start, end, "highlight")
            marker(start, start + 2)
            marker(end - 2, end)
          } else mark(start, end, "tag")
        }
      }
    }
    return Decoration.set(decorations, true)
  }

  return ViewPlugin.fromClass(class {
    decorations
    constructor(view: EditorView) { this.decorations = decorate(view) }
    update(update: ViewUpdate) {
      if (update.docChanged || update.viewportChanged || update.selectionSet ||
        update.focusChanged || syntaxTree(update.startState) !== syntaxTree(update.state))
        this.decorations = decorate(update.view)
    }
  }, {decorations: plugin => plugin.decorations})
}
