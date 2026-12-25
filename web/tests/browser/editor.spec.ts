import {expect, test, type Page} from "@playwright/test"
import type {ViteDevServer} from "vite"
import type {NoteEditor} from "../../client/editor"

declare global {
  interface Window {
    editor: NoteEditor
    events: {links: string[]; errors: string[]; paths: string[]; edits: number}
  }
}

let vite: ViteDevServer
test.beforeAll(async () => {
  const {createServer} = await import("vite")
  vite = await createServer({
    configFile: false,
    server: {host: "127.0.0.1", port: 0, hmr: false},
    optimizeDeps: {entries: ["tests/browser/editor.html"]}
  })
  await vite.listen()
})
test.afterAll(async () => { await vite?.close() })
test.beforeEach(async ({page}) => {
  await page.goto(vite.resolvedUrls!.local[0] + "tests/browser/editor.html")
  await page.waitForFunction(() => !!window.editor)
})
test.afterEach(async ({page}) => {
  expect(await page.evaluate(() => window.events?.errors)).toEqual([])
  expect(await page.pageErrors()).toEqual([])
})

const load = (page: Page, text: string) => page.evaluate(source => window.editor.load(source, 0), text)
const mode = (page: Page, value: number) => page.evaluate(n => window.editor.setMode(n), value)
const text = (page: Page) => page.evaluate(() => window.editor.text())
const select = (page: Page, line: number, column = 0, length = 0) =>
  page.evaluate(args => { window.editor.reveal(...args); window.editor.focus() }, [line, column, length] as const)

test("live syntax, tasks, links and separate reading view", async ({page}) => {
  const source = "# Title\n\n- [ ] Task\n- [x] Done\n\n[[Home|Start]] [Next](Next.md) #Work\n\n```js\nconst n = 1\n```"
  await load(page, source)
  await expect(page.locator(".ve-h1")).toHaveText("Title")
  await expect(page.locator(".ve-task")).toHaveCount(2)
  await expect(page.locator(".ve-tag")).toHaveText("#Work")
  await page.locator(".ve-task").first().check()
  expect(await text(page)).toContain("- [x] Task")
  await page.locator('[data-ve-link="Home"]').click({modifiers: ["Control"]})
  await mode(page, 1)
  await expect(page.locator(".ve-h1")).toHaveText("# Title")
  await expect(page.locator(".ve-task")).toHaveCount(0)
  await mode(page, 2)
  await expect(page.locator(".cm-editor")).toBeHidden()
  await expect(page.locator(".ve-reader h1")).toHaveText("Title")
  await expect(page.locator(".hljs-keyword")).toHaveText("const")
  await page.locator(".ve-reader").getByRole("link", {name: "Next"}).click()
  expect(await page.evaluate(() => window.events.links)).toEqual(["Home", "Next.md"])
  await page.evaluate(() => window.editor.insert("ignored"))
  expect(await text(page)).toEqual(source.replace("[ ]", "[x]"))
})

test("settings and modes preserve keyboard edits, undo and source-line numbering", async ({page}) => {
  await load(page, "Milk")
  await page.evaluate(() => { window.editor.reveal(1, 0, 4); window.editor.focus() })
  await page.keyboard.press("ControlOrMeta+b")
  expect(await text(page)).toBe("**Milk**")
  await mode(page, 3)
  await page.evaluate(() => window.editor.focus())
  await page.keyboard.press("ControlOrMeta+z")
  expect(await text(page)).toBe("Milk")
  await page.keyboard.press("End")
  await page.keyboard.press("ControlOrMeta+Enter")
  await page.keyboard.press("End")
  await page.keyboard.press("Enter")
  expect(await text(page)).toBe("- [ ] Milk\n")
  await expect(page.locator(".cm-activeLineGutter")).toHaveText("2")
  await page.evaluate(() => window.editor.configure({"editor/lineNumbers": false, "editor/fontSize": 19}))
  await expect(page.locator(".cm-gutters")).toHaveCount(0)
  await mode(page, 0)
  await expect(page.locator(".cm-content")).toHaveCSS("font-size", "19px")
  await page.evaluate(() => { window.editor.reveal(1, 10); window.editor.focus() })
  await page.keyboard.press("Enter")
  expect(await text(page)).toBe("- [ ] Milk\n- [ ] \n")
})

test("copy and cut whole lines, paste above the caret and undo", async ({page, context}) => {
  await context.grantPermissions(["clipboard-read"])
  await load(page, "one\n  two\nthree")
  await select(page, 2, 4)
  await page.keyboard.press("ControlOrMeta+c")
  expect(await page.evaluate(() => navigator.clipboard.readText())).toBe("  two\n")
  await select(page, 3, 2)
  await page.keyboard.press("ControlOrMeta+v")
  expect(await text(page)).toBe("one\n  two\n  two\nthree")
  await page.keyboard.insertText("|")
  expect(await text(page)).toBe("one\n  two\n  two\nth|ree")

  await mode(page, 3)
  await select(page, 4, 1)
  await page.keyboard.press("ControlOrMeta+x")
  expect(await text(page)).toBe("one\n  two\n  two")
  expect(await page.evaluate(() => navigator.clipboard.readText())).toBe("th|ree\n")
  await page.keyboard.press("ControlOrMeta+z")
  expect(await text(page)).toBe("one\n  two\n  two\nth|ree")
})

test("blank lines can be moved without cutting the boundary of a paged note", async ({page, context}) => {
  await context.grantPermissions(["clipboard-read"])
  await load(page, "one\n\nthree")
  await select(page, 2)
  await page.keyboard.press("ControlOrMeta+x")
  expect(await text(page)).toBe("one\nthree")
  await page.keyboard.press("ControlOrMeta+v")
  expect(await text(page)).toBe("one\n\nthree")
  await page.evaluate(() => window.editor.load("partial\n", 3, 5, {hasNextSection: true, startsMidLine: true}))
  await select(page, 1, 2)
  await page.keyboard.press("ControlOrMeta+x")
  await select(page, 2)
  await page.keyboard.press("ControlOrMeta+x")
  expect(await text(page)).toBe("partial\n")
  expect(await page.evaluate(() => navigator.clipboard.readText())).toBe("\n")
  await select(page, 1, 3)
  await page.keyboard.press("ControlOrMeta+v")
  expect(await text(page)).toBe("par\ntial\n")
})

test("selected text and external clipboard text still paste inline", async ({page, context}) => {
  await context.grantPermissions(["clipboard-write"])
  await load(page, "red\ngreen field")
  await select(page, 1)
  await page.keyboard.press("ControlOrMeta+c")
  await select(page, 2, 0, 6)
  await page.keyboard.press("ControlOrMeta+v")
  expect(await text(page)).toBe("red\nred\nfield")
  await load(page, "blue field")
  await page.evaluate(() => navigator.clipboard.writeText("red\n"))
  await select(page, 1, 5)
  await page.keyboard.press("ControlOrMeta+v")
  expect(await text(page)).toBe("blue red\nfield")
  await select(page, 1, 0, 5)
  await page.keyboard.press("ControlOrMeta+x")
  await select(page, 2)
  await page.keyboard.press("ControlOrMeta+v")
  expect(await text(page)).toBe("red\nblue field")
})

test("paste and drop follow the insertion point through asynchronous uploads", async ({page}) => {
  await load(page, "Here")
  await page.evaluate(async () => {
    const target = document.querySelector(".cm-content")!
    const data = new DataTransfer()
    data.items.add(new File(["image"], "a|b.png", {type: "image/png"}))
    target.dispatchEvent(new ClipboardEvent("paste", {clipboardData: data, bubbles: true, cancelable: true}))
    window.editor.insert("typed ")
    await window.editor.finishImports()
  })
  expect(await text(page)).toBe("![a\\|b](../_images/a%7Cb.png)\ntyped Here")
  await load(page, "Text")
  await page.evaluate(async () => {
    const target = document.querySelector(".cm-line")!
    const {x, y} = target.getBoundingClientRect()
    const files = new DataTransfer()
    for (const name of ["x.png","y.png"]) files.items.add(new File(["test"], name, {type: "image/png"}))
    target.dispatchEvent(new DragEvent("drop", {
      dataTransfer: files, clientX: x + 1, clientY: y + 2, bubbles: true, cancelable: true
    }))
    await window.editor.finishImports()
  })
  expect(await text(page)).toBe("![x](../_images/x.png)\n![y](../_images/y.png)\nText")
})

test("image alignment and handle resize persist in Markdown, reading and undo", async ({page}) => {
  const source = "Above\n\n![Photo|300|center](../_images/photo.jpg)\n\nBelow"
  await load(page, source)
  await page.locator(".ve-frame img").click()
  await page.getByRole("button", {name: "Align right"}).click()
  const handle = await page.locator('[data-corner="sw"]').boundingBox()
  await page.mouse.move(handle!.x + 9, handle!.y + 9)
  await page.mouse.down()
  await page.mouse.move(handle!.x + 109, handle!.y + 9, {steps: 6})
  await page.mouse.up()
  expect(await text(page)).toBe(source.replace("300|center", "200|right"))
  await mode(page, 2)
  const img = page.locator(".ve-reader img")
  await expect(img).toHaveCSS("width", "200px")
  await expect(img).toHaveAttribute("data-align", "right")
  await mode(page, 0)
  await page.evaluate(() => { window.editor.undo(); window.editor.undo() })
  expect(await text(page)).toBe(source)
  await page.evaluate(() => window.editor.redo())
  expect(await text(page)).toBe(source.replace("center", "right"))
})

test("unsafe HTML, scripts, remote resources and fenced images stay inert", async ({page}) => {
  const requests: string[] = []
  await page.route("https://example.org/**", route => {
    requests.push(route.request().url())
    return route.abort()
  })
  const payload = [
    '<img src="https://example.org/x.png" onerror="window.injected=true">',
    "<script>window.injected=true</script>",
    "[unsafe](javascript:alert(1))",
    "[[javascript:alert(1)|bad]]",
    "![remote](https://example.org/photo.png)",
    "![escaped](%2F%2Fexample.org/other.png)",
    "![data](data:image/png;base64,AAAA)",
    "```md\n![Local](local.png)\n```"
  ].join("\n\n")
  await load(page, payload)
  await expect(page.locator(".ve-editor img[src]")).toHaveCount(0)
  await expect(page.locator(".cm-content")).toContainText("![Local](local.png)")
  await mode(page, 2)
  await expect(page.locator(".ve-reader pre")).toContainText("![Local](local.png)")
  await expect(page.locator(".ve-reader img[src],.ve-reader script,.ve-reader [onerror]")).toHaveCount(0)
  await expect(page.locator(".ve-reader [role=link]")).toHaveCount(0)
  expect(await page.evaluate(() => window.events.paths)).toEqual([])
  expect(await page.evaluate(() => "injected" in window)).toBe(false)
  expect(requests).toEqual([])
})
