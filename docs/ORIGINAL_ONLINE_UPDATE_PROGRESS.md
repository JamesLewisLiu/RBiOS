# Original online-update progress owner

The recovered `COnlineUpdateProgress` owner is part of the original CBootScene at
`+684`; it is not the generic hidden startup span.

## Instruction evidence

`official-process-layer-submit.json` and `official-testroot-progress.json`
recover `10136FD0`, `10136F10`, `10136E30`, `10136E40` and `101373B0`.
`10136FD0` draws only when the update owner is active and the update service is
available. It places the status heading at `(v2 - 40, v15 - 60)`, the update
text at `(v2, v15 - 30)`, the progress rectangle at `(v2, v15)` with
`width = progress * 384 / 1000` and height `26`, and the numeric status at
`(v27, v26)`. The observed owner coordinates resolve to `(384, 667)` for the
progress rectangle and `(576, 672)` for the numeric status. The numeric text is
formatted as `progress / 10`, `progress % 10`; the wait text appends one dot
for each `tick % 240 / 60`.

`10136E40` creates the rectangle owner at `+28` with level 19 and the outline
owner at `+60` with level 18, each with capacity 1024. It initializes the
progress count to zero. `10136E30` increments the count. The rectangle is
submitted through `10029460`; the outline owner receives the text/outline draw
through its virtual callback. Both owners are released on the inactive branch
before the next scene frame.

## Native boundary

The current native `OriginalGameMain` admits the progress-layer creation
callback at `FramePart::progress`, but does not yet expose an online-update
owner or its nonempty geometry through `BootFrame`. It must remain an explicit
pending feature until the callback's colors, text resource selection and
`10029460` vertex ownership are connected. Do not turn the generic empty
progress spans into a fabricated bar.
