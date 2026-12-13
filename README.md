# Markdown Viewer

![Markdown Viewer reading a folder of notes](docs/screenshot.png)

Reads a folder of Markdown files the way GitHub shows them: tables, task
lists, strikethrough, autolinks, code blocks highlighted by language, quotes,
and Mermaid diagrams, in the colors of the Omarchy theme. A navigator on the left shows the folder's subfolders and
Markdown files; folders with nothing to read are left out. A file that changes
on disk is shown again as soon as it is saved, and links to other Markdown
files and to headings open right here, with back and forward.

It never changes a file. To edit one, right-click it (or press Menu) to open
its folder in the file manager, open it in the default app for Markdown, or
pick any app installed for Markdown or text, VS Code included.

## Code and diagrams

A fenced code block with a language (```` ```python ````, ```` ```ts ````,
```` ```sh ````, and the rest [bat](https://github.com/sharkdp/bat) knows) is
highlighted by bat, which every Omarchy install has, in the theme's terminal
colors. Without bat, code shows plain. A ```` ```mermaid ```` block is drawn as its diagram
(flowcharts, sequence, class, state, ER, Gantt, and the rest), in the theme's
colors too; until it is drawn, or if it can't be, its source shows, with what
went wrong below it.

Diagrams are drawn by the [Mermaid](https://mermaid.js.org) library bundled
in the app, in a hidden Qt WebEngine page that starts with the first diagram
and can load nothing from the network or the disk.

## Install

On Omarchy, once the package is published:

```sh
omarchy-pkg-add omarchy-mdview
```

Or build the latest release from source into `~/.local`, on Omarchy or any
Arch system:

```sh
curl -fsSL https://raw.githubusercontent.com/cicorias/omarchy-mdview/main/install.sh | bash
```

Add `-s -- --version v0.1.0` after `bash` for a particular release, or
`-s -- --uninstall` to remove it again. Run it again to update.

## Use

```sh
omarchy-mdview ~/notes            # a folder, with its README open
omarchy-mdview ~/notes/todo.md    # a file, with its folder in the navigator
omarchy-mdview                    # whatever was open last time
```

Started from a terminal, it opens its window and gives the prompt straight
back. Add `-f` (`--foreground`) to keep it attached and see its output.

## Shortcuts

| Key | Action |
|-----|--------|
| `O` | Open a folder |
| `Shift+O` | Open a file |
| `↑` `↓` | Move through the files |
| `←` `→` | Close or open a folder |
| `Enter` | Open the selected file or folder |
| `B` | Show or hide the navigator |
| `Space` / `Shift+Space` | Scroll down or up a page |
| `J` `K` | Scroll down or up |
| `G` / `Shift+G` | Go to the top or the bottom |
| `Alt+←` `Alt+→` | Back or forward |
| `E` | Open the file in its default app |
| `F` | Open its folder in the file manager |
| `Menu` / `Shift+F10` | More ways to open it |
| `Ctrl+=` `Ctrl+-` `Ctrl+0` | Larger, smaller, or normal text |
| `R` | Reload |
| `?` | Show or hide the shortcuts |
| `Q` | Quit |

## Build

```sh
bin/test                                  # build and run the tests offscreen
cmake --install build --prefix ~/.local   # put it in the app launcher
```

C++ and Qt Quick, built with CMake into one binary. Markdown is parsed by Qt's
own GitHub dialect and laid out as rich text; code is highlighted by bat, and
only Mermaid diagrams need Qt WebEngine. On Omarchy, everything it needs to
build and run is already installed, so the installer above asks for no
password. It follows
the Omarchy theme and language live, and runs on any Linux desktop, falling
back to a dark palette without Omarchy.

Mermaid is vendored as `src/mermaid/mermaid.min.js` (MIT, its license and
version beside it); to update it, replace that file from the `mermaid` npm
package's `dist/` and its `VERSION`.
