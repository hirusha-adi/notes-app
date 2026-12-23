import type { Note, Section } from './api'
import { box, el, run, tip, tool } from './ui'

export function paged(note: Note) {
  return note.start > 0 || note.end < note.size
}

// Remember only the bounds of visited sections. After a splice the following
// offsets move by the number of bytes inserted, not by the character count.
export class Sections {
  private earlier: number[] = []
  private later: number[] = []
  private slider = el('input', 'grow')
  private label = el('span')
  private prev = tool('arrow-left', 'Previous section  Ctrl+Alt+Left', () => this.go(false))
  private next = tool('arrow-right', 'Next section  Ctrl+Alt+Right', () => this.go(true))
  private footer = box('vrow ve-sections', this.prev, this.slider, this.label, this.next)

  constructor(pane: HTMLElement, private go: (forward: boolean) => Promise<void>,
              jump: (offset: number) => Promise<void>) {
    pane.append(this.footer)
    this.slider.type = 'range'
    this.slider.min = '0'
    this.slider.step = '1'
    tip(this.slider, 'Jump to section')
    this.slider.onchange = () => run(() => jump(this.slider.valueAsNumber))
  }

  show(note: Note) {
    this.footer.hidden = !paged(note)
    if (this.footer.hidden) return
    this.prev.disabled = !note.start
    this.next.disabled = note.end === note.size
    this.slider.max = String(Math.max(0, note.size - 1))
    this.slider.value = !note.start ? '0' : this.next.disabled ? this.slider.max : String(note.start)
    const start = Math.floor(100 * note.start / note.size)
    const end = Math.ceil(100 * note.end / note.size)
    this.label.textContent = start + '–' + end + '%'
    this.slider.setAttribute('aria-valuetext', this.label.textContent)
  }

  adjacent(note: Note, forward: boolean): Section {
    return {
      revision: note.revision,
      direction: forward ? 1 : -1,
      boundary: (forward ? this.later : this.earlier).at(-1)
    }
  }

  saved(before: Note, after: Note) {
    const delta = after.end - before.end
    if (delta) this.later = this.later.map(offset => offset + delta)
    this.show(after)
  }

  move(before: Note, after: Note, direction?: number) {
    if (direction) {
      const forwards = direction > 0
      const visited = forwards ? this.earlier : this.later
      if (before.start !== before.end) visited.push(forwards ? before.start : before.end)
      ;(forwards ? this.later : this.earlier).pop()
      if (before.firstLine) {
        const text = forwards ? before.text : after.text
        const breaks = text.match(/\n/g)?.length ?? 0
        after.firstLine = before.firstLine + direction * breaks
      }
    } else this.reset()
    this.show(after)
  }

  reset() {
    this.earlier = []
    this.later = []
  }
}
