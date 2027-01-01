import {Compartment, EditorState, type Extension} from "@codemirror/state"
import {EditorView, highlightActiveLineGutter, lineNumbers} from "@codemirror/view"
import {history, undo, undoDepth, redo} from "@codemirror/commands"
import {indentUnit} from "@codemirror/language"
import {markdown, markdownLanguage} from "@codemirror/lang-markdown"
import {languages} from "@codemirror/language-data"
import {commands, lineClipboard, type SectionEdges} from "./commands"
import {imageBlocks} from "./images"
import {preview, styles} from "./preview"
import {allowedLink, serializeImage} from "./references"
import "./editor.css"

export interface EditorCallbacks {
  change(): void
  image(file: File): Promise<string>
  url(path: string): string
  link(path: string): void
  error(message: string): void
  cursor?(line: number, column: number): void
}

const markdownSupport = markdown({
  base: markdownLanguage, codeLanguages: languages, addKeymap: false, completeHTMLTags: false
})
const clamp = (n: number, min: number, max: number) => Math.max(min, Math.min(n, max))
const Live = 0, Read = 2, Plain = 3
type Span = {from: number, to: number}

export class NoteEditor {
  private readonly view: EditorView
  private readonly shell = document.createElement("div")
  private readonly reader = document.createElement("article")
  private readonly appearance = new Compartment()
  private readonly wrapping = new Compartment()
  private lineWrapping: Extension = EditorView.lineWrapping
  private readonly figures = imageBlocks(path => this.callbacks.url(path))
  private mode = Live
  private firstLine = 1
  private settings: Record<string, unknown> = {}
  private imports = Promise.resolve()
  private renderId = 0
  private pendingLine = 0
  private pending = new Set<Span>()

  constructor(host: HTMLElement, private readonly callbacks: EditorCallbacks) {
    this.shell.className = "ve-editor"
    this.reader.className = "ve-reader"
    this.reader.tabIndex = 0
    this.reader.setAttribute("aria-label", "Reading view")
    this.reader.hidden = true
    this.reader.onclick = event => this.follow(event)
    this.reader.onkeydown = event => { if (event.key === "Enter") this.follow(event) }
    host.append(this.shell)
    this.view = new EditorView({state: this.state(""), parent: this.shell})
    this.shell.append(this.reader)
    this.configure({})
  }

  private follow(event: Event) {
    const link = (event.target as HTMLElement).closest<HTMLElement>("[data-ve-link]")
    const target = link?.dataset.veLink
    if (!target || !allowedLink(target)) return false
    event.preventDefault()
    this.callbacks.link(target)
    return true
  }

  private extensions(): Extension {
    const plain = this.mode === Plain
    const tabs = clamp(Math.round(Number(this.settings["editor/tabWidth"]) || 4), 2, 8)
    return [
      EditorState.tabSize.of(tabs),
      indentUnit.of(" ".repeat(tabs)),
      commands(plain, this.settings["editor/continueLists"] !== false),
      plain ? this.settings["editor/lineNumbers"] === false ? [] : [
        lineNumbers({formatNumber: n => this.firstLine ? String(this.firstLine + n - 1) : ""}),
        highlightActiveLineGutter()]
        : [markdownSupport, styles, preview(this.mode === Live)],
      this.mode === Live ? this.figures : []
    ]
  }

  private state(doc: string, edges: SectionEdges = {}) {
    return EditorState.create({doc, extensions: [
      history(), this.wrapping.of(this.lineWrapping),
      EditorView.contentAttributes.of({"aria-label": "Markdown editor", spellcheck: "false"}),
      this.appearance.of(this.extensions()),
      EditorView.domEventHandlers({
        mousedown: event => (event.ctrlKey || event.metaKey) && this.follow(event),
        paste: event => this.receive(event, event.clipboardData),
        dragover: event => {
          if (!event.dataTransfer?.types.includes("Files")) return false
          event.dataTransfer.dropEffect = "copy"
          event.preventDefault()
          return true
        },
        drop: event => this.receive(event, event.dataTransfer, this.view.posAtCoords({x: event.clientX, y: event.clientY}))
      }),
      lineClipboard(edges),
      EditorView.updateListener.of(update => {
        if (update.docChanged) {
          // Keep the insertion point anchored during asynchronous image hashing.
          for (const span of this.pending) {
            span.from = update.changes.mapPos(span.from, -1)
            span.to = update.changes.mapPos(span.to, -1)
          }
          if (this.mode === Read) void this.renderRead(update.state.doc.toString())
          this.callbacks.change()
        }
        if (update.docChanged || update.selectionSet) this.cursor()
      })
    ]})
  }

  private cursor() {
    const {doc, selection} = this.view.state
    const line = doc.lineAt(selection.main.head)
    this.callbacks.cursor?.(line.number, selection.main.head - line.from)
  }

  configure(settings: Record<string, any>) {
    this.settings = settings
    const font = clamp(Number(settings["editor/fontSize"]) || 16, 12, 24)
    const mono = clamp(Number(settings["editor/monoSize"]) || 15, 11, 24)
    const width = Number(settings["editor/textWidth"])
    this.shell.style.setProperty("--ve-font", font + "px")
    this.shell.style.setProperty("--ve-mono-size", mono + "px")
    this.shell.style.setProperty("--ve-column", [740, 960, 1200].includes(width) ? width + "px" : "100%")
    this.view.dispatch({effects: this.appearance.reconfigure(this.extensions())})
    this.view.requestMeasure()
  }

  load(text: string, mode = Live, firstLine = 1, edges?: SectionEdges) {
    this.pending.clear()
    this.mode = mode
    this.firstLine = firstLine
    this.view.setState(this.state(text, edges))
    this.view.scrollDOM.scrollTop = this.reader.scrollTop = 0
    this.display()
    this.cursor()
  }

  setFirstLine(first: number) {
    if (first === this.firstLine) return
    this.firstLine = first
    this.view.dispatch({effects: this.appearance.reconfigure(this.extensions())})
  }

  setWordWrap(enabled: boolean) {
    // Keep a visible caret in view without jumping back to it if the user scrolled away.
    let scrollIntoView = false
    if (this.view.inView) {
      const caret = this.view.coordsAtPos(this.view.state.selection.main.head)
      const {top, bottom} = this.view.scrollDOM.getBoundingClientRect()
      scrollIntoView = !!caret && caret.bottom > top && caret.top < bottom
    }
    this.reader.classList.toggle("no-wrap", !enabled)
    this.lineWrapping = enabled ? EditorView.lineWrapping : []
    this.view.dispatch({effects: this.wrapping.reconfigure(this.lineWrapping), scrollIntoView})
  }

  setMode(mode: number) {
    if (mode === this.mode) return
    const source = this.mode === Read ? this.reader : this.view.scrollDOM
    const scroll = source.scrollTop / Math.max(1, source.scrollHeight - source.clientHeight)
    this.mode = mode
    this.view.dispatch({effects: this.appearance.reconfigure(this.extensions())})
    this.display(scroll)
  }

  // Keep the Markdown renderer and syntax highlighting out of startup. A
  // different mode, page or tab can supersede the request during a download.
  private async renderRead(text: string, scroll = 0) {
    const id = ++this.renderId
    try {
      const {render} = await import("./reader")
      if (id !== this.renderId) return
      render(this.reader, text, path => this.callbacks.url(path))
      if (this.pendingLine) this.reveal(this.pendingLine)
      else this.reader.scrollTop = scroll * (this.reader.scrollHeight - this.reader.clientHeight)
    } catch {
      if (id !== this.renderId) return
      this.reader.textContent = text
      this.callbacks.error("Could not render Markdown. Showing plain text.")
    }
  }

  private display(scroll = 0) {
    ++this.renderId
    this.pendingLine = 0
    this.reader.replaceChildren()
    this.shell.dataset.mode = String(this.mode)
    this.view.dom.hidden = this.mode === Read
    this.reader.hidden = this.mode !== Read
    if (this.mode === Read) void this.renderRead(this.text(), scroll)
    else this.view.requestMeasure()
  }

  text() { return this.view.state.doc.toString() }
  focus() { this.mode === Read ? this.reader.focus() : this.view.focus() }
  undo() { if (this.mode !== Read) return undo(this.view) }
  undoDepth() { return undoDepth(this.view.state) }
  redo() { if (this.mode !== Read) return redo(this.view) }
  selected() {
    const {from, to} = this.view.state.selection.main
    return {from, to}
  }
  insert(text: string) {
    if (this.mode === Read) return
    const {from, to} = this.selected()
    this.replace(from, to, text)
  }
  replace(from: number, to: number, text: string) {
    const insert = this.view.state.toText(text)
    this.view.dispatch({changes: {from, to, insert}, selection: {anchor: from + insert.length}, scrollIntoView: true})
  }
  reveal(line: number, column = 0, length = 0) {
    const doc = this.view.state.doc
    const row = doc.line(clamp(line, 1, doc.lines))
    const anchor = row.from + clamp(column, 0, row.length)
    const head = clamp(anchor + length, anchor, doc.length)
    if (this.mode === Read) {
      this.pendingLine = this.reader.childNodes.length ? 0 : row.number
      let block: HTMLElement | undefined
      for (const node of this.reader.querySelectorAll<HTMLElement>("[data-line]")) {
        if (Number(node.dataset.line) > row.number) break
        block = node
      }
      block?.scrollIntoView({block: "start"})
    } else this.view.dispatch({selection: {anchor, head}, effects: EditorView.scrollIntoView(anchor, {y: "center"})})
  }
  revealPosition(position: number, length: number) {
    const doc = this.view.state.doc
    const anchor = clamp(position, 0, doc.length)
    const head = clamp(position + length, anchor, doc.length)
    this.view.dispatch({selection: {anchor, head}, effects: EditorView.scrollIntoView(anchor, {y: "center"})})
  }

  private receive(event: Event, data: DataTransfer | null, drop?: number | null) {
    if (!data?.files.length) return false
    event.preventDefault()
    const files = Array.from(data.files).filter(file =>
      file.type.startsWith("image/") || /\.(png|jpe?g|webp|bmp|gif|tiff?|avif)$/i.test(file.name))
    if (!files.length) this.callbacks.error("Drop an image file to add it to the note.")
    else {
      if (drop != null) this.view.dispatch({selection: {anchor: drop}})
      void this.importImages(files)
    }
    return true
  }

  importImages(files: File[]) {
    if (this.mode === Read) {
      this.callbacks.error("Switch to an editing view to insert images.")
      return Promise.resolve()
    }
    const span = this.selected()
    const selection = this.view.state.sliceDoc(span.from, span.to)
    this.pending.add(span)
    this.imports = this.imports.then(async () => {
      const lines: string[] = []
      for (const file of files) {
        if (!this.pending.has(span)) return
        try {
          const url = await this.callbacks.image(file)
          if (url) lines.push(serializeImage({alt: file.name.replace(/\.[^.]+$/, ""), url, align: "left", width: 0}))
        } catch (error) { this.callbacks.error(error instanceof Error ? error.message : String(error)) }
      }
      if (!this.pending.delete(span) || !lines.length) return
      const {from, to} = span
      const {state} = this.view
      const end = state.sliceDoc(from, to) === selection ? to : from
      const follow = this.selected().from === from && this.selected().to === end
      const insert = (from === state.doc.lineAt(from).from ? "" : "\n") + lines.join("\n") + "\n"
      this.view.dispatch({changes: {from, to: end, insert}, scrollIntoView: follow,
        selection: follow ? {anchor: from + insert.length} : undefined})
      for (const later of this.pending) {
        if (later.from === from && later.to === from) later.from = later.to = from + insert.length
      }
    })
    return this.imports
  }
  finishImports() { return this.imports }

  destroy() {
    ++this.renderId
    this.pending.clear()
    this.view.destroy()
    this.shell.remove()
  }
}
