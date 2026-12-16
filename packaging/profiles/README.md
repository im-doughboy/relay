# Profile pictures

Relay's own characters for profile pictures: 68 in eight families (Relay crew, animals, space,
fantasy, friendly monsters, everyday heroes, sports and villains), chosen as on Netflix, a row
for each family. See **Profiles for each person** in ROADMAP.md.

- Each is a 512 × 512 JPEG on a solid background colour. Relay rounds the corners; the pictures
  don't.
- `profiles.json` lists them in the order they're shown: `id` (what a profile keeps), `family`,
  `file`, `colour` (the background, to fill the space while a picture loads) and `label` (English,
  for screen readers). Relay shows the family names in the profile's language by their `id`.
- A family with `"kids": false` (the villains) isn't offered to kids profiles.
- They're original characters, made for Relay with Higgsfield in December 2026. Higgsfield's
  terms leave the pictures with the owner, for any use and with no credit needed. They're part of
  Relay, under its licence.

## Adding one

Keep to the same look, so a new picture sits beside the others: the template is in `prompt.txt`
(Nano Banana 2.1, square, 1k), with the character and a background colour the family doesn't
already use much. Check that it shows no text, letters, numbers or logos, and that it doesn't look
like a character from a film, show or game. Save it at 512 × 512 and add it to `profiles.json`.
