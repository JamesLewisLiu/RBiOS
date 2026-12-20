# Original resources

Select a directory retaining this original layout:

~~~text
GameRoot/
  modules/reflecbeat.dll
  prop/avs-config.xml
  prop/ea3-config.xml
  prop/app-config.xml
  prop/defaults/
  dev/nvram/ea3-config.xml
  dev/nvram/eacoin.xml
  dev/nvram/clock.xml
  dev/raw/
  dev/vfs/drive_e/up/
  data/
    graphics_characard/
    graphics_font/
    graphics_jacket2/
    graphics_rb6/
    graphics00/
    others/
    sound/
      ply2/
      2dx2/
      ...
~~~

Keep original names, extensions, formats and bytes. Preserve the update directory even when empty. The [boot watcher](ORIGINAL_BOOT_FRAMES.md) does not remove or recreate it. The [optional factory drive](ORIGINAL_DEVICE_BOOT.md) is scoped to `dev/vfs/drive_g` if already present. It is not required. Do not add a marker to work around an unavailable device. Select the common parent of data and modules using Original directory. A security-scoped bookmark retains access; import does not pre-extract, copy or transcode the game directory.

The catalog bridge verifies this exact build:

~~~text
MBR:J:A:A:2019121100
ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8
~~~

The DLL is data, not executable code on iPad. Other builds need independent analysis.

| Format | Implemented reading | Limits |
| --- | --- | --- |
| PLY / RBFF v20 | 44-byte header, objects, commands, extras, preparation and scheduling | No full original replay/device validation |
| IFS | KBinXML manifest, member ranges and bytes | No general super-IFS merging; current files do not require it |
| Textures | BGRA argb8888rev, AVSLZ, zero-compressed-length pixels, borders and UV crop | Not an arbitrary IFS image decoder |
| SD9 / 2dx | Original RIFF wrapper, stereo PCM16/MS ADPCM and fact count | Single-entry 2dx; unsupported layouts fail |
| Fonts | Original files retained | Game font layout not restored; shell uses system fonts |
| AFP | AFP/BSI/GE2D exported symbols, matrices, images, labels and supported scripts | Full VM, original pages and dynamic bindings remain incomplete |

Images and PCM are created only in memory. Audio is decoded in blocks for AVAudioPlayerNode. The stage uses its sample clock; timestamped touches share the monotonic host reference. The Apple archive and simulator tests pass; device synchronization remains unmeasured. AFP transforms original geometry corners for SpriteKit warps rather than exporting animation images. Stage-frame rectangular masks use the same coordinate transform. All 86 large character cards are complete single bitmaps; source cut edges are documented in [CHARACTER_RESOURCES](CHARACTER_RESOURCES.md).

rbinspect GAME_ROOT audits PLY/IFS/SD9/2dx without writing PNG, WAV or replacement packages. [VALIDATION](VALIDATION.md) records coverage.

python -B tools/hash_original.py creates a local snapshot and refuses to overwrite it. Add --verify to check the file set, sizes and SHA-256. The current 4,834-file snapshot was created during implementation; it is not a pre-session baseline.

## Original startup recovery entry

The default entry additionally requires the unchanged prop/avs-config.xml next to data/ and modules/. It verifies modules/reflecbeat.dll before parsing the configuration. Do not copy only data/ and the DLL for this route. The default `fs` mounts are scoped to the selected root. A supported clock is read without modification. If the canonical clock is missing, its parent directory must already exist and be writable; the app creates only the original binary cabinet clock document. Backups are separate under Application Support. Unsupported existing files, redirected writes and missing permissions produce visible errors. The SNTP reader optionally uses an existing `dev/nvram/sntp.xml` and does not create one. The [launcher](ORIGINAL_LAUNCHER.md) can install missing cabinet defaults and back up and replace EA3/eacoin files when the original markers are absent. The app configuration can be omitted for an empty `param` root. Use an isolated configuration copy to test. Startup currently stops before EA3 boot for this layout; successful import does not enter the game. Other resource formats remain unchanged. See [startup entry](ORIGINAL_STARTUP_ENTRY.md).
