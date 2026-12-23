// Keep the layout suffix and escaping in sync with desktop/src/images/Images.cpp.
export type Alignment = "left" | "center" | "right"
export interface Reference { alt: string; url: string; width: number; align: Alignment }
export type Resolve = (path: string) => string

export function parseImage(source: string): Reference | undefined {
  if (source.length > 16384) return
  const text = source.trim()
  if (!text.startsWith("![") || !text.endsWith(")")) return
  const parts = [""]
  let i = 2
  for (; i < text.length && text[i] !== "]"; i++) {
    if (text[i] === "|") parts.push("")
    else {
      if (text[i] === "\\" && "\\[]|".includes(text[i + 1])) i++
      parts[parts.length - 1] += text[i]
    }
  }
  if (text[i + 1] !== "(") return
  let url = text.slice(i + 2, -1).trim()
  if (url.startsWith("<") && url.endsWith(">")) url = url.slice(1, -1)
  if (!url || url.includes("](") || url.includes("\n")) return
  let align: Alignment = "left", width = 0
  const last = parts.at(-1)
  if (parts.length > 1 && (last === "left" || last === "center" || last === "right")) {
    align = last
    parts.pop()
  }
  const size = parts.at(-1)!.trim()
  if (parts.length > 1 && /^\d+$/.test(size) && Number(size) <= 65535) {
    width = Number(size)
    parts.pop()
  }
  return {alt: parts.join("|"), url, align, width}
}

export function serializeImage({alt, url, align, width}: Reference): string {
  const safe = alt.replace(/[\\|[\]]/g, "\\$&").replace(/[\r\n]/g, " ")
  const suffix = width || align !== "left" ? `|${width}|${align}` : ""
  return `![${safe}${suffix}](${url})`
}

// Resolve through the workspace endpoint only. Never fetch a remote image
// merely because someone opened a Markdown file.
export function localURL(path: string, resolve: Resolve): string {
  try {
    if (!path || /^[\s/]|[:\\\x00-\x1f]/.test(decodeURIComponent(path))) return ""
    const src = resolve(path)
    if (!src) return ""
    const url = new URL(src, document.baseURI)
    return url.origin === location.origin && /^(https?:|blob:)$/.test(url.protocol) ? url.href : ""
  } catch {
    return ""
  }
}

export function imageElement(ref: Reference, src: string): HTMLImageElement {
  const img = document.createElement("img")
  img.alt = ref.alt
  img.decoding = "async"
  img.loading = "lazy"
  img.draggable = false
  img.className = "ve-image"
  img.dataset.align = ref.align
  if (ref.width) img.width = ref.width
  const missing = () => {
    img.classList.add("ve-missing")
    img.alt = "Image unavailable · " + (ref.alt || ref.url)
  }
  if (src) {
    img.onerror = missing
    img.src = src
  } else missing()
  return img
}

export function allowedLink(path: string) {
  return !/^[\s/\\]|[\x00-\x1f]/.test(path) && (!/^[a-z][a-z\d+.-]*:/i.test(path) || /^(https?:\/\/|mailto:)/i.test(path))
}
