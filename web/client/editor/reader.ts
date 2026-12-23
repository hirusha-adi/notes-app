import MarkdownIt from "markdown-it"
import DOMPurify from "dompurify"
import hljs from "highlight.js/lib/common"
import {imageElement, parseImage, localURL, type Reference, type Resolve} from "./references"

const md = new MarkdownIt({
  html: false,
  highlight(source, language) {
    if (!language || source.length > 100_000 || !hljs.getLanguage(language)) return ""
    return hljs.highlight(source, {language, ignoreIllegals: true}).value
  }
})

const escape = md.utils.escapeHtml

// Only application-generated markup reaches the reader. In particular no
// <img src> is parsed before its destination has passed the workspace check.
md.renderer.rules.image = (tokens, index, _options, env) => {
  const images = env!.images as Reference[]
  const token = tokens[index]
  const url = String(token.attrGet("src") ?? "")
  const ref = parseImage("![" + token.content + "](" + url + ")")
    ?? {alt: token.content, url, align: "left", width: 0}
  return '<span data-ve-image="' + (images.push(ref) - 1) + '"></span>'
}

md.renderer.rules.text = (tokens, index) => {
  const text = tokens[index].content
  let result = "", last = 0
  for (const m of text.matchAll(/\[\[([^\[\]|\n]+)(?:\|([^\[\]\n]*))?\]\]|==([^=\n]+)==|(?<![\p{L}\p{N}_])#[\p{L}\p{N}\p{M}_.+/-]+/gu)) {
    result += escape(text.slice(last, m.index))
    if (m[1]) {
      result += '<a data-ve-link="' + escape(m[1].trim()) + '">' + escape(m[2] || m[1]) + "</a>"
    } else if (m[3]) result += "<mark>" + escape(m[3]) + "</mark>"
    else result += '<span class="ve-tag">' + escape(m[0]) + "</span>"
    last = m.index + m[0].length
  }
  return result + escape(text.slice(last))
}

export function render(host: HTMLElement, text: string, resolve: Resolve) {
  const images: Reference[] = []
  const tokens = md.parse(text, {})
  for (let i = 0; i < tokens.length; i++) {
    const token = tokens[i]
    if (token.map && !token.hidden && token.type !== "inline") token.attrSet("data-line", String(token.map[0] + 1))
    if (token.type === "list_item_open") {
      const first = tokens[i + 2]?.children?.[0]
      const task = first?.type === "text" ? /^\[([ xX])\]\s+/.exec(first.content) : null
      if (task && first) {
        token.attrSet("class", task[1] === " " ? "ve-open" : "ve-done")
        first.content = first.content.slice(task[0].length)
      }
    }
  }

  const fragment = DOMPurify.sanitize(md.renderer.render(tokens, md.options, {images}), {
    RETURN_DOM_FRAGMENT: true, USE_PROFILES: {html: true}, FORBID_TAGS: ["img", "style", "script"]
  })
  if (!fragment) throw new Error("Markdown could not be rendered safely.")
  for (const holder of fragment.querySelectorAll<HTMLElement>("[data-ve-image]")) {
    const ref = images[Number(holder.dataset.veImage)]
    holder.replaceWith(imageElement(ref, localURL(ref.url, resolve)))
  }
  for (const anchor of fragment.querySelectorAll("a")) {
    const target = anchor.getAttribute("href") || anchor.dataset.veLink
    anchor.removeAttribute("href")
    if (!target || !allowedLink(target)) continue
    anchor.dataset.veLink = target
    anchor.title = target
    anchor.setAttribute("role", "link")
    anchor.tabIndex = 0
  }
  for (const code of fragment.querySelectorAll("pre code")) {
    const pre = code.parentElement!
    const copy = document.createElement("button")
    copy.type = "button"
    copy.textContent = "Copy"
    copy.onclick = async () => {
      try {
        await navigator.clipboard.writeText(code.textContent ?? "")
        copy.textContent = "Copied"
      } catch {
        copy.textContent = "Copy failed"
      }
      setTimeout(() => { copy.textContent = "Copy" }, 1500)
    }
    pre.prepend(copy)
  }
  host.replaceChildren(fragment)
}

export function allowedLink(path: string) {
  return !/^[\s/\\]|[\x00-\x1f]/.test(path) && (!/^[a-z][a-z\d+.-]*:/i.test(path) || /^(https?:\/\/|mailto:)/i.test(path))
}
