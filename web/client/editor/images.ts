import {StateField, type Range, type Text} from "@codemirror/state"
import {Decoration, EditorView, WidgetType, type DecorationSet} from "@codemirror/view"
import {redo, undo} from "@codemirror/commands"
import {AlignLeft, AlignCenter, AlignRight, createElement} from "lucide"
import {imageElement, localURL, parseImage, serializeImage, type Reference, type Resolve} from "./references"

class ImageBlock extends WidgetType {
  constructor(readonly source: string, readonly ref: Reference, readonly url: string) { super() }

  eq(other: ImageBlock) { return this.source === other.source && this.url === other.url }
  get estimatedHeight() { return 160 }

  toDOM(view: EditorView) {
    const {ref} = this
    const root = document.createElement("div")
    root.className = "ve-figure"
    root.dataset.align = ref.align
    const box = document.createElement("div")
    box.className = "ve-frame"
    box.tabIndex = 0
    box.setAttribute("aria-label", "Edit image " + ref.alt)
    root.append(box)
    const image = imageElement(ref, this.url)
    image.onload = () => view.requestMeasure()
    image.onpointerdown = event => {
      event.preventDefault()
      box.focus({preventScroll: true})
    }
    box.append(image)

    // Resolve the line at the time of the action. Typing above the widget
    // can move its position without constructing a new DOM element.
    const line = () => view.state.doc.lineAt(view.posAtDOM(root))
    const update = (patch: Partial<Reference>) => {
      const {from, to, text} = line()
      if (text !== this.source) return
      const insert = serializeImage({...ref, ...patch})
      if (insert === text) return
      view.dispatch({changes: {from, to, insert}, userEvent: "input.image"})
      const element = view.domAtPos(from + insert.length, -1).node
      const parent = element instanceof HTMLElement ? element : element.parentElement
      const figure = parent?.closest(".cm-line")?.nextElementSibling
      figure?.querySelector<HTMLElement>(".ve-frame")?.focus({preventScroll: true})
    }
    box.ondblclick = event => {
      if (event.target !== image) return
      view.dispatch({selection: {anchor: line().from + 2}})
      view.focus()
    }
    box.onkeydown = event => {
      const command = event.metaKey || event.ctrlKey
      if (command && event.key.toLowerCase() === "z") (event.shiftKey ? redo : undo)(view)
      else if (command && event.key.toLowerCase() === "y") redo(view)
      else if (event.key === "Escape") view.focus()
      else if (event.key === "Delete" || event.key === "Backspace") {
        const {from, to} = line()
        view.dispatch({changes: {from, to: Math.min(to + 1, view.state.doc.length)}})
        view.focus()
      } else return
      event.preventDefault()
      event.stopPropagation()
    }
    const bar = document.createElement("div")
    bar.className = "ve-image-tools"
    for (const [align, icon] of [["left", AlignLeft], ["center", AlignCenter], ["right", AlignRight]] as const) {
      const button = document.createElement("button")
      button.type = "button"
      button.title = "Align " + align
      button.setAttribute("aria-label", button.title)
      button.setAttribute("aria-pressed", String(ref.align === align))
      button.append(createElement(icon, {width: 17, height: 17}))
      button.onclick = () => update({align})
      bar.append(button)
    }
    box.append(bar)
    for (const corner of ["nw", "ne", "sw", "se", "w", "e"]) {
      const handle = document.createElement("span")
      handle.className = "ve-handle"
      handle.dataset.corner = corner
      handle.title = "Resize image"
      handle.onpointerdown = event => {
        event.preventDefault()
        handle.setPointerCapture(event.pointerId)
        const initial = image.getBoundingClientRect()
        const max = root.clientWidth
        const height = parseFloat(getComputedStyle(image).maxHeight)
        const ratio = initial.width / Math.max(initial.height, 1)
        const limit = Math.min(max, 65535, isFinite(height) ? height * ratio : max)
        let width = Math.round(initial.width)
        handle.onpointermove = move => {
          const dx = move.clientX - event.clientX, dy = move.clientY - event.clientY
          const delta = corner.length > 1 && Math.abs(dy) > Math.abs(dx)
            ? dy * ratio * (corner.startsWith("n") ? -1 : 1)
            : dx * (corner.endsWith("w") ? -1 : 1) * (ref.align === "center" ? 2 : 1)
          width = Math.round(Math.max(8, Math.min(limit, initial.width + delta)))
          image.width = width
          view.requestMeasure()
        }
        const stop = () => {
          handle.onpointermove = handle.onpointerup = handle.onpointercancel = null
        }
        handle.onpointercancel = () => {
          stop()
          if (ref.width) image.width = ref.width
          else image.removeAttribute("width")
        }
        handle.onpointerup = () => {
          stop()
          if (width !== Math.round(initial.width)) update({width})
        }
      }
      box.append(handle)
    }
    return root
  }
}

// A direct state decoration reserves space for block images. Only rebuild
// when an image line or a fence boundary changed, otherwise map positions.
function scan(doc: Text, resolve: Resolve): DecorationSet {
  let offset = 0, fence = ""
  const ranges: Range<Decoration>[] = []
  for (const line of doc.iterLines()) {
    const start = offset
    offset += line.length + 1
    const match = /^\s*(`{3,}|~{3,})/.exec(line)
    if (match) {
      if (!fence) fence = match[1]
      else if (match[1].startsWith(fence) && !line.slice(match[0].length).trim()) fence = ""
    } else if (!fence && line.includes("![")) {
      const ref = parseImage(line)
      if (ref) {
        const widget = new ImageBlock(line, ref, localURL(ref.url, resolve))
        ranges.push(Decoration.widget({widget, block: true, side: 1}).range(start + line.length))
      }
    }
  }
  return Decoration.set(ranges)
}

export function imageBlocks(resolve: Resolve) {
  return StateField.define<DecorationSet>({
    create: state => scan(state.doc, resolve),
    update(value, tr) {
      if (!tr.docChanged) return value
      const affects = (doc: Text, from: number, to: number) =>
        /!\[|```|~~~/.test(doc.sliceString(doc.lineAt(from).from, doc.lineAt(to).to))
      let rebuild = false
      tr.changes.iterChangedRanges((a, b, c, d) => {
        rebuild ||= affects(tr.startState.doc, a, b) || affects(tr.newDoc, c, d)
      })
      return rebuild ? scan(tr.newDoc, resolve) : value.map(tr.changes)
    },
    provide: field => EditorView.decorations.from(field)
  })
}
