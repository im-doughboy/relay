# Design references

`awesome-design-md/` is a copy of [VoltAgent/awesome-design-md](https://github.com/VoltAgent/awesome-design-md)
(commit 7bbe41f, 6 December 2026): 134 DESIGN.md files, each a style guide an AI agent can follow,
analysed from a company's website. Its README lists them with a line on each. MIT licence, in
`awesome-design-md/LICENSE`.

They're here to look up how others solve a layout: a settings page, a row of cards, tabs, a dark
surface. They aren't Relay's look. Relay's colours, type and sizes are in `qml/Theme.qml`, and new
screens match the ones already built. Take ideas from them, never a company's colours, logo or look.
None of them is a TV app, so check anything taken from them with a remote: every control reachable
with the arrow keys, focus always visible, text readable from the sofa.

`quick-menu/` is Relay's own: the design for the TV quick menu (0.9), pictures and what it does.

To update the copy, then change the commit above:

```
git clone --depth 1 https://github.com/VoltAgent/awesome-design-md /tmp/awesome-design-md
rm -rf design/awesome-design-md/design-md
cp -r /tmp/awesome-design-md/design-md /tmp/awesome-design-md/README.md /tmp/awesome-design-md/LICENSE design/awesome-design-md/
```
