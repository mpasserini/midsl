import {readFileSync, writeFileSync} from "node:fs"
import {join} from "node:path"
import {fileURLToPath} from "node:url"

const packages = [
  "@codemirror/autocomplete",
  "@codemirror/commands",
  "@codemirror/language",
  "@codemirror/lint",
  "@codemirror/search",
  "@codemirror/state",
  "@codemirror/streamparser",
  "@codemirror/view",
  "@lezer/common",
  "@lezer/highlight",
  "@lezer/lr",
  "@marijn/find-cluster-break",
  "codemirror",
  "crelt",
  "style-mod",
  "w3c-keyname"
]

const output = ["Third-party licenses for the bundled CodeMirror runtime", ""]
const root = fileURLToPath(new URL("..", import.meta.url))

for (const name of packages) {
  const directory = join(root, "node_modules", name)
  const metadata = JSON.parse(readFileSync(join(directory, "package.json"), "utf8"))
  let license = `License: ${metadata.license || "See package"}`
  for (const filename of ["LICENSE", "LICENSE.md", "LICENSE.txt", "license", "license.md"]) {
    try {
      license = readFileSync(join(directory, filename), "utf8")
      break
    } catch (error) {
      if (error.code !== "ENOENT")
        throw error
    }
  }
  output.push("=".repeat(72), `${name} ${metadata.version}`, "", license.trim(), "")
}

writeFileSync(join(root, "..", "resources", "web", "THIRD_PARTY_LICENSES.txt"), output.join("\n") + "\n")
