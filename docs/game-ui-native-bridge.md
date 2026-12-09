# Native Game UI bridge

Phase 1 of VISE's native Game UI table: one versioned C ABI (`vise_gameui_api_v1`) that reaches the
title's own UI, with Lua bindings in `vise.gameui`. The table always covers every surface; surfaces
whose phase has not landed answer `VISE_ERR_NOT_SUPPORTED`.

This is the native table only. The Luau facade (`scripts/lib/game_ui.luau`) stays optional and is not
required by this bridge.

## What works now

| Surface | State | Notes |
|---|---|---|
| HUD notices: `tip` (type 4), `toast` (11), `banner` (0), `big` (1), `card` (12), `choice` (7) | implemented | Builds the record with the title's own constructor, fills literal strings, posts through the manager's queue. `choice` posts the type 7 band and puts its answers on prompt-manager prompts. |
| Raw HUD types `hud_show(type, ...)`: 0, 1, 3, 4, 6, 7, 8, 11, 12 | implemented | Types 3 (green bar), 6 (pink line) and 8 (three lines) have their own constructors and field offsets. Type 7 accepts up to four answers. Type 2 is refused by the title's own filter; 5, 9, 10 and 13 have no record/maker. |
| `notice_cancel` / `hud_poll` | implemented | Cancel calls `HUD::_CLEAR_MESSAGE_REQUEST(type, id)` and hides any choice prompts; poll reports a type 7 answer press (1..4). |
| Prompts (`prompt_show`, `prompt_pressed`, `prompt_hide`) | implemented | The title's prompt manager: register, types 7/17, `INPUT_CONTEXT_A`, standard mode, plain-string label, end registration. |
| Interaction groups (`group_show`, `group_poll`, `group_close`) | implemented as prompts | The handbook's group menu never drew; the observed behavior was one plain prompt per choice. Each label is `heading choice`; poll returns 1..count and hides the group, or 0 while none is pressed. |
| Pictures (`picture_load`, `picture_release`) | implemented | WIC decode, the title's texture/dictionary/TxdStore insertion, card picture pair and holder-guarded release; see the Pictures section. |
| Pages (`page_show`, `page_update`, `page_poll`, `page_close`) | implemented | Alert screen with our text-hook heading and button labels, a literal body, stock background presets and A/B/X/Y/fifth polling. |
| Phone (app, reminder, message, feed, wallpaper, picture) | partial | Wallpaper (M0) and one grid app (M1) are implemented; the rest need their own item writers. |
| Radio station/tile (`radio.station_add/remove/tile_set`) | implemented | Replaces a visible stock slot in the wheel's registry with a station of ours (WKTT index 20 first) and sets its text label and tile picture; byte-checked. |
| Pause rows (`pause.row_add/row_remove`) | implemented | Up to four rows cloned from Settings' layout source; A opens one alert page per row. Byte-checked, not run. |
| Settings section/rows (`settings.section_add/remove`, `row_add/remove`) | implemented | One section at the end of Display with up to eight bool-switch rows lent from the tab's own rows; `settings_row_poll` reports changes. Byte-checked, not run. |

Known display limits from the handbook, kept rather than faked:

- Type 3 was posted in the handbook's run and drew a green bar with none of its words; the text
  field is filled but its visibility is unverified here.
- Type 7's four input rows never drew in the handbook's run even with valid actions. This bridge
  leaves the rows empty and uses prompts for the answers, exactly like the handbook's exported
  choice.
- Type 2 is refused by the title's filter (category 0 in the handbook's runs); it is not exposed.

## Verification status

- **Build gate.** Addresses are for `1.0.2.1` only. The core refuses another build string and every
  surface answers `NOT_SUPPORTED`.
- **Byte checks.** Every game function in the table is compared against the running image before it is
  used. The installer logs `game ui address table: hud verified=<n> missing=<n>` and makes no game call
  until every required byte matches. Verified counts are 15/15 HUD (manager, post, allocator, string
  setter, lock, unlock and nine type constructors 0/1/3/4/6/7/8/11/12), 2/2 prompt direct symbols and
  8/8 picture symbols (create, dictionary make/add, register, key exists, slot holders/remove, texture
  release). The TxdStore object's vtable is checked against `0x1461CF7C0` before any picture call.
  The page/text table adds 6/6 symbols (text lookup, alert manager, push, remove, update and the
  button-event handler); both detours are installed only after that check. The picture override adds
  4/4 symbols (store lookup, wrap, ready test, natural size) and a five-site gate byte group; the
  override installs only when all of them match. Radio adds 2/2 symbols (station parser and reader)
  plus the radio vtable check. Phone adds 14/14 symbols (two binding handlers, the field and grid-clear
  handlers, the localized-text handler, the grid writer and notify implementations, lock/unlock); its
  five hooks install only after all fourteen match. Pause adds 7/7 symbols: the six parser/attach/
  send/route entries and `pause.is_panel`. The six core entries are required; a missing
  `pause.is_panel` falls back to the known container vtables instead of disabling the surface.
- **Constructors.** Read from the executable: every implemented type constructor takes only the record
  (`rcx`) and stores its own type immediate before calling the shared base constructor. Fields and
  offsets were confirmed against the script fillers and the code constructors for 0, 1, 3, 4, 6, 7, 8,
  11 and 12.
- **Prompt commands.** The seven prompt commands, `HUD::_CLEAR_MESSAGE_REQUEST` and the prompt polls
  are invoked through the core's native registry, whose entries are accepted only when the handler's
  embedded 64-bit id matches. The two functions called directly (pool lookup and the plain-string
  setter) are byte-checked.
- **Not run in game.** This work was built and byte-checked but not launched with the game. Which
  surfaces are verified by bytes only: all of them. Live HUD, prompt and group verification is the
  next step; treat "implemented" as "address-checked and code-reviewed", not "seen drawing".
- **Not profile-driven yet.** The address table lives in `core/src/game_ui.cpp`, gated by build
  `1.0.2.1` and byte checks. A `hooks.game_ui` profile section with `locate` patterns is the planned
  follow-up; the profile schema and parser are unchanged by this phase.
## C ABI

`core/include/vise/game_ui.hpp`:

```c
typedef struct vise_gameui_api_v1 {
    uint32_t size;       /* sizeof(vise_gameui_api_v1) */
    uint32_t version;    /* VISE_GAMEUI_API_VERSION (1) */
    uint32_t available;  /* 1 when at least one surface verified */
    uint32_t reserved;
    void* ctx;

    vise_status_t (*status)(void* ctx, const char** out_text);

    vise_status_t (*notice_show)(void* ctx, int32_t kind, const char* title,
                                 const char* body, uint64_t picture_key,
                                 float seconds, const char* const* answers,
                                 uint32_t answer_count, uint32_t* out_id);
    vise_status_t (*notice_cancel)(void* ctx, uint32_t id);

    vise_status_t (*hud_show)(void* ctx, int32_t type, const char* title,
                              const char* body, uint64_t picture_key,
                              float seconds, const char* const* answers,
                              uint32_t answer_count, uint32_t* out_id);
    vise_status_t (*hud_poll)(void* ctx, uint32_t id, int32_t* out_answer);

    vise_status_t (*prompt_show)(void* ctx, const char* desc, uint32_t* out_id);
    vise_status_t (*prompt_pressed)(void* ctx, uint32_t id, int32_t* out_pressed);
    vise_status_t (*prompt_hide)(void* ctx, uint32_t id);

    vise_status_t (*group_show)(void* ctx, const char* heading,
                                const char* const* choices, uint32_t choice_count,
                                uint32_t* out_id);
    vise_status_t (*group_poll)(void* ctx, uint32_t id, int32_t* out_choice);
    vise_status_t (*group_close)(void* ctx, uint32_t id);

    vise_status_t (*picture_load)(void* ctx, const char* path, const char* name,
                                  uint64_t* out_key);
    vise_status_t (*picture_release)(void* ctx, uint64_t key);

    vise_status_t (*page_show)(void* ctx, const char* heading, const char* body,
                               const char* const* buttons, uint32_t button_count,
                               uint32_t priority, uint32_t background,
                               uint64_t* out_handle);
    vise_status_t (*page_close)(void* ctx, uint64_t handle);
    vise_status_t (*page_update)(void* ctx, uint64_t handle, const char* heading,
                                 const char* body);
    vise_status_t (*page_poll)(void* ctx, uint64_t handle, int32_t* out_slot);

    /* phone, pause/settings, radio ... */
} vise_gameui_api_v1;
```

Every function takes `ctx` first. `size` and `version` are checked before use. Text is
NUL-terminated UTF-8, at most 255 bytes, no control characters.

Notice kinds: `VISE_GAMEUI_NOTICE_TIP/TOAST/BANNER/BIG/CARD/CHOICE`. `picture_key` is an asset key
already present in the title's picture store (0 = none); only banner and card use it. `seconds <= 0`
takes the kind default (tip 7.5, toast 5, banner 4, big 4, card 5, choice 8); the maximum is 60.

`notice_show` and `hud_show` answer the title's message id. The record's ownership moves to the queue
when posted; a refused record is freed by the queue's own filter path, so the caller never frees it.
`answers` is used by type 7 only: each string becomes a prompt-manager prompt. `hud_poll` returns the
pressed answer as 1..4, or 0 while none is pressed; a type 7 notice with answers that runs out of
prompt support answers `NOT_SUPPORTED` before posting.

## HUD implementation

Under the scripts' UI command lock:

1. `message_manager()`; no manager means no post.
2. Allocate the type's record size from the title's allocator (0/1/3/4/6/7/8/11/12 =
   0xD8/0x70/0x80/0x68/0x70/0xF8/0x88/0x68/0xC8).
3. Run the type's code constructor (`(record)` only).
4. Fill the shared header: category (`+0x34`), type (`+0x48`), seconds (`+0x4C`); sound and buttons 0.
5. Fill literal strings with the title's string setter:
   - banner: title at `+0xD0`, picture key in both picture slots (`+0x60`, `+0x98`);
   - big: headline at `+0x60`, body at `+0x58`;
   - tip/toast/green bar/pink line (4/11/3/6): one line at `+0x60`;
   - three lines (8): first at `+0x58`, second at `+0x60` (third field empty);
   - choice band (7): title at `+0x60`, line at `+0x70`; its four input rows stay empty;
   - card: title at `+0x98`, line at `+0xA8`, picture key at `+0x58`.
6. `post(manager, type, record)`; the queue runs the type filter and its prepare step, assigns the id,
   and frees a refused record.
7. Unlock. A fault in any step disables notices until restart.

Category values are the title's own where read: banner `0xB603BEDA`, tip `0xEDE11BCF`, card
`0x33104E7C`, choice `0xF77A5ECE`; the others keep 0.

Type 3's numbers, type 6's leading number and type 8's amount/style fields are left at the
constructor's defaults (0). The handbook's run drew type 3 without its words; the field is still
filled so a live run can confirm.

## Prompt implementation

On a thread that is inside a title script (TLS script machine with a non-null record handler and state
not 7):

1. `_UI_PROMPT_REGISTER_BEGIN() -> handle`.
2. `_UI_PROMPT_SET_TYPE(handle, 7)` and `(handle, 17)`; `_UI_PROMPT_SET_CONTROL_ACTION(handle,
   INPUT_CONTEXT_A)`; `_UI_PROMPT_SET_STANDARD_MODE(handle, 0)`.
3. Under the scripts' lock: resolve the prompt with the pool lookup, then set the literal label with
   the builder's plain-string setter (`prompt, 0, text`).
4. `_UI_PROMPT_END_REGISTRATION(handle)` hands it to the prompt manager.

`prompt_pressed` asks `_UI_PROMPT_IS_JUST_PRESSED(handle)`, which is true for one manager update; poll
it once per tick. `prompt_hide` deletes a prompt this table made. A prompt belongs to the script VISE
was ticking in and goes away when that script ends; make it again if that happens.

## Groups and choice answers

The handbook's group path never made the title draw a menu: the three choices drew as three plain
prompts with no heading. This bridge implements that observed behavior:

- `group_show(heading, choices, count)` creates one prompt per choice, labelled `heading choice`.
- `group_poll(id)` polls each prompt; on a press it hides the group and returns the 1-based choice,
  otherwise 0. The group stays open until a press or `group_close(id)`.
- `group_close(id)` hides every prompt of the group.

Type 7 `choice` uses the same prompt-per-answer path for its `answers`; the band itself draws title
and line. The four rows at `+0x78` are not filled, because the handbook saw none of them draw even
with valid actions. `hud_poll(id)` reports the chosen answer.

If the prompt manager cannot be used (no verified commands, not on a script thread, or a fault), a
group or a type 7 notice with answers answers `NOT_SUPPORTED`/`UNAVAILABLE` instead of pretending.

## Pictures

`picture_load(path, name?)` decodes a PNG/JPEG/BMP/GIF inside the scripts folder, inserts a texture
dictionary into the title's TxdStore and returns a 64-bit key that `notice_show`/`hud_show` accept as
`picture_key`. `picture_release(key)` removes only an entry the bridge inserted.

**Implemented and byte-checked** (still not seen in a game run):

- **Decode:** WIC (`GUID_WICPixelFormat32bppRGBA`) to a tight `width*4` RGBA buffer. PNG, JPEG, BMP
  and GIF (first frame) are accepted; 1 byte..8 MiB, 1..2048 pixels a side, no transparency
  premultiplication. Rows are top-down; format `0x1c` is `DXGI_FORMAT_R8G8B8A8_UNORM`, so the first
  pixel byte is red, then green, blue, alpha.
- **Texture creation:** the title's own path, as the 1x1 defaults (`0x141E70010`) and the 128x1
  gradient caller use it. Descriptor (`0x14501F4A0` layout, filled directly): `u16 width`, `u16 height`,
  `u16 mips=1`, `u8 1`, `u8 format=0x1c`, `u8 0xff`, `u8 0`, `u8 1`. Source descriptor: `{+0 pixels,
  +8 bytes, +0x10/+0x18/+0x20 zero}` (0x28 bytes). Call `0x14034BEB0(key=0, &desc, 0, 2, &source, 8,
  0, &zero30, 0, null)`, which also runs `0x14193DE10` (`tex_create_d3d_resource`) and the tiler
  `0x1416F7100`; it returns the texture object (or null).
- **Dictionary:** allocate 0x40 with `0x144F97130`, `0x141D5A370(dict)` (vtable `0x146623780`, holder
  `+0x18 = 1`), add the texture with `0x145C061F0(dict, joaat(name), texture)`.
- **Register:** key = low 64-bit half of MurmurHash3 x64-128 (seed 0, lowercased; the known title keys
  such as `loading_screen_01` = `0x4139DEC467B6636B` match this half, not the sum). The TxdStore object
  is `0x14AB42E88`, checked for vtable `0x1461CF7C0` before use; its key table is `0x14AB42F08` with
  buckets/count `0x14AB42F18`/`0x14AB42F20`. A key already present (`0x141D5A310`) is rejected before
  creation. `0x141D5A3E0(&store, &slot, key, dict)` adds the slot; `0x3fffff` means refused.
- **Card/banner drawing:** a bridge key is written into the card's own store pair (`+0x58` key 0,
  `+0x60` = dictionary key, `+0x68` = `joaat(name)`), so the card's prepare uses the store lookup and
  no asset override. Title asset keys still go in `+0x58` unchanged.
- **Release:** only when `0x14503F4F0(store, slot) == 1` and the texture's holder word (`+0x46`) is 1.
  Drop the dictionary holder (`lock dec +0x18`, vtable slot 0 at zero), then
  `0x1425EFAF0(&store, slot)`. If either count is still higher the call answers `UNAVAILABLE`; retry
  after a frame or two.
- **Ownership/cache:** at most 16 pictures, cached by canonical path and key. A second load of the same
  path returns the same key without creating again; the same file under a different name, or a key
  already in the TxdStore, is refused. Only entries the bridge inserted can be released.
- **Threading:** the call runs on the game script thread under the scripts' UI lock, under the fault
  guard. The handbook inserted on the title's UI thread and notes the key table is lockless; this is a
  remaining risk for a live run.

Banner (`type 0`) picture slots keep the title asset-key path only: their dictionary/name field layout
is different from the card's and was not verified. An asset-table key collision is not separately
probed (the asset lookup reads a loader-rewritten `gs:` value); the TxdStore key check covers the
dictionary space.

### Asset override and picture gate

A loaded picture's key is also answerable as an **asset id**, which is what phone icons, wallpapers
and radio tiles use.

- Hook `0x144037A10` (entry `41 56 56 57 53 48 83 EC 58 48 89 CF 4C 89 C1`, patch 16). For a key in
  our picture table (or an alias added by `picture_bind`) it calls the store lookup
  `0x141A2FED0(renderer=[context+0x18], use=1, pictureKey, joaat(name), &place)` and wraps the result
  with `0x144036F20(renderer, texture, 0, [data+0x10], 0x3fffff, pictureKey, &place)`. Every other key
  goes to the title.
- Picture gate: the call-site group is checked byte for byte before the hooks go in:
  `0x13B88D7 e8 44 01 00 00`, `0x22CAD03 e8 18 DD 0E FF`, `0x15BE764 e8 F7 01 00 00`,
  `0x173CB25 e8 F6 BE C7 FF`, `0x13B89C7 e8 04 10 5B 00`. The first two and the type 12 slot site all
  call the ready test `0x1413B8A20`; the natural-size site calls `0x1415BE960`. We hook those two
  callees: ready returns 4 ("loaded") for our keys, size writes our width/height. The other two sites
  are checked but not changed.
- Four override symbols (store lookup, wrap, ready test, natural size) are byte-checked 4/4; all five
  gate sites must match or the override is not installed. A fault disables the override until restart.
- `picture_bind(assetKey, pictureKey)` answers an existing title asset id with one of our loaded
  pictures (for a stock phone icon or radio tile); the alias goes away with the picture.
- Status: byte-checked and fake-tested, not run. Phone/radio pictures depend on this override; card
  pictures use the `_txd`/`_txn` pair instead and do not need it.

Known keys for the 2x2 test picture (`scripts/examples/game_ui_quadrants.png`, red/green top,
blue/white bottom) are reported by the example; the test host checks four known title keys against the
MM3 implementation.

## Pages and the text hook

Every title label is a hash resolved through the text tables, so pages need a text hook before they
can use our heading and button words.

**Text hook (implemented, byte-checked, not run):**

- Hook `0x037580D0` (entry `41 57 41 56 41 55 41 54 56 57 55 53 48 83 EC 78`, patch 16) with an
  `InlineHook`. The detour answers only hashes in our range and forwards every other lookup to the
  trampoline.
- Range: `0x4C415250 + 1 .. +256` ("LARP"), at most 256 strings, 1..255 bytes, no control characters,
  deduplicated by text. Each hash owns a stable synthetic text entry: vtable `+8` writes the string
  pointer to `record + 0x18` and returns true; the other slots return 0. The hook also writes the
  title's any-table id `0xFFFFFFFEA5B67FD4` into the table/`tableFound` words, which is what makes the
  text handle count as loaded. Title hashes outside the range are never answered by us.
- The hot lookup path reads an atomic hash table without a lock; insertion is serialized. A mapping is
  published (entry, then hash with release) before it can be returned.

**Alert page (implemented, byte-checked, not run):**

- Manager `0x053D54B0` (pointer `0x09E24DF8`), push `0x023598B0(mgr, headingHash, bodyLiteral,
  *ButtonConfig, priority, backgroundHash) -> u64`, remove `0x02358900(mgr, handle)`, update
  `0x02359A50(mgr, handle, headingHash, body)`.
- `ButtonConfig` is 0x18 bytes: five u32 label hashes at `+0`, hold flags byte at `+0x14`. We create
  the heading/button hashes through the text hook, so custom words draw in the title's alert screen.
- Body is a literal, up to 4 KiB, NUL-terminated, empty rejected; the title hashes it for the handle.
- Background presets 1..6 map to the handbook's hashes (6 = `0x750CBA04`, 2 = `0x9E2894F1`, ...); 0
  means no art.
- `page_poll` uses a detour on `WarningScreenMgr::OnButtonEvent` `0x02358620` (patch 16). It records the
  last action for our handles and always forwards the event to the title; it never swallows one.
  Actions map to slots 1=A (`0xBECD815A`), 2=B (`0x946F81F8`), 3=X (`0x2C7A6CD3`), 4=Y (`0x8980CFAB`),
  5=fifth (`0xB93B4F98`); 0 means no press. Poll clears the slot.
- Pages are off (`NOT_SUPPORTED`) unless all six page/text symbols byte-match and both detours install.
  A fault in push/remove/update disables pages until restart.
- Handles are the title's `(headingHash << 32) | bodyHash` value; two pages with the same heading and
  body share one handle. Up to 8 pages are tracked. `page_close` always asks the title to remove a
  non-zero handle, even when the tracking map no longer has it (a hot reload clears the map), so an
  orphaned page can still be closed; it returns `UNAVAILABLE` only when the alert manager is gone.

## Pause rows

`pause.row_add(label)` adds up to four rows to the pause list. The list's layout source is edited
before the parser, and the attached widget tree is walked to map our copies.

- **Parser match.** The element is a `Children` with six row children followed by the hidden
  `rage__fwuiStackPanel`. The source nodes do **not** carry a reliable child-count at a fixed offset,
  so the check counts children by walking `+0x48`/`+0x30` (and the parser's array form `+0x50`/`+0x58`
  when the `+0x1A` array flag is set). It accepts 6..10 children, requires the five rows before
  Settings and the Settings row itself to have at least three children, and accepts a trailing stack
  panel with at most four. This tolerates the stack-panel type/child-count and an extra trailing
  child. The detour also matches nested parse calls, so a pause list below the layout root is found
  on this build. When the parser sees a 6..9-child candidate it logs
  `game ui pause parser: element=... children=N [i class=... type=... n=...]`; a match logs
  `game ui pause parser: pause list matched ...`, and attach keeps logging
  `our rows went into <k> sources of the pause list since the last attach` (k should be 1).
- **Attach walk.** Only a panel is allowed to expose children at `+0x16C`/`+0x170`; a text/leaf
  widget has arbitrary data there. The walk calls the title's own `pause.is_panel` (`0x593240`,
  entry bytes `56 57 48 83 EC 28 48 8D 7C 24 24 48 89 CE 48 89 F9`) and returns for every node it
  rejects. If `pause.is_panel` cannot be byte-verified, the walk falls back to the known container
  vtables (screen `0x061A1AC0`, panel `0x0631AD00`, row `0x06310470`, grid `0x063100A0`,
  `0x061A0F90`, `0x061A7660`) and skips unknown nodes. `find_text_with_hash` and `set_text_hashes`
  use the same gate, so the Settings-label search never reads a leaf's `+0x16C`/`+0x170`.
- **Faults.** A walk fault logs `game ui pause rows: widget walk faulted; keeping the surface on
  and skipping this attach` and leaves `pause_ready` set. One bad node no longer turns the whole
  pause surface off; the next open retries.

## Phone

Phone surfaces are being landed in milestones. M0 (wallpaper) and M1 (one grid app) are live; the
rest answer **NOT_SUPPORTED** with argument validation in place. The phone is not native UI: its home
grid, reminders, WhatUp conversations, social feed and wallpaper are **script-heap objects owned by
the phone's script** (`cellphone` `0xC44A10D7`). The handbook's proven implementations hook the
script command stream and mutate those objects with the VM's type registration, GC handles and list
writes; VISE core has no general VM object writer, so calling a title constructor alone would produce
an unregistered object and no draw.

| Surface | State | Missing piece |
|---|---|---|
| `phone.app_add` / `app_remove` | implemented | One grid icon added inside the phone's fill window; remove takes only ours out. |
| `phone.reminder_add` | NOT_SUPPORTED | reminder item `0x3233D6B0` in the home object's list `+0x30` |
| `phone.message_send` | NOT_SUPPORTED | WhatUp `0xCBA665B2` conversation `0xE6AAEE78` and its message list |
| `phone.feed_post` | NOT_SUPPORTED | social app `0x09D28E26` / post `0x94B462FC` list |
| `phone.wallpaper_set` | implemented | Home object `+0x50` write and field notify; repeated at each open. |
| `phone.picture_set` | NOT_SUPPORTED | the same app-object picture fields |

Icons and wallpaper pictures are ready on the native side once the object layer exists: `picture_load`
returns an asset id and the asset override/gate above answers it. The Lua names, argument checks and
offline error paths are live.

### Phone script-object writer (M0: wallpaper)

The first phone milestone is live. It does not allocate and does not add a GC handle; it only writes
one 8-byte field into the object the phone's script already registered and tells the UI.

- **Home object.** `_REGISTER_OBJECT` (handler `0x044CCEE0`, RVA; `movabs 0xa6f162820ac173a1` at
  `+0x9e`) is detoured with a `NearHook` over its first 13 whole instructions (the next byte is a
  relative branch, so it must not move). A call whose name is `0x5AF9E133` and whose class
  `[object]` has type `0x910D6A0F` at `+0x18` gives the home object; VISE keeps the field base
  (`object + 8`, as field offsets are measured from `+8`) and clears it on
  `_DATABINDING_UNREGISTER_OBJECT` (handler `0x044CE460`, first 12 bytes).
- **Wallpaper field.** `home + 0x50` is the 64-bit picture key (`0x1DB2724F`). `phone.wallpaper_set`
  writes the key and calls the title's own field-notify implementation `0x141517F10` (RVA
  `0x01517F10`) on `&home+0x50`, under the scripts' UI lock `0x14AAD44E0`.
- **Repeat at each open.** The script rewrites `+0x50` from its own state as the phone opens, so a
  `NearHook` (first 13 bytes) on `_EVENTS_UI_NOTIFY_FIELD_CHANGED` (handler `0x044CC9A0`) notices
  `&home+0x50` after the script's own notification and writes our key back, then notifies again.
  The key is also re-applied when the home object registers.
- **Errors.** `NOT_SUPPORTED` when the phone symbols or the home object are absent; the wanted key is
  kept for the next open. `UNAVAILABLE` off the script thread or after a fault. No barrier is needed:
  the value is a raw 64-bit picture key, not a heap reference.
- **Diagnostics.** `phone.wallpaper_set` logs
  `game ui phone: wallpaper write key=0x... home=... ok|failed` (or `home=(null) queued`);
  `picture_load` logs `game ui picture: decoded first=#RRGGBBAA checksum=0x...` so a blank or white
  decode is visible; the asset override logs
  `game ui asset override: asset=0x... picture=0x... size=WxH` once per changed asset, so a run
  shows whether the home asks our key at all. These are user-call/open-time lines, not per-frame.

The name-table path (`0x149E24948`, lookup `0x1459D44B0`, binding `+0x4C8` handle) is documented in
the handbook but is not used: the registration hook yields the live object pointer directly, which
avoids relying on the runtime hash table and handle encoding. All phone symbols are byte-checked
(14/14) before any hook installs; a mismatch leaves the surface `NOT_SUPPORTED`.

### Phone grid app (M1: one icon)

The second milestone adds one icon of ours to the home grid. It allocates, so it does so **only inside
the phone's own fill window**.

- **Window and landing.** The grid list is `home+0x28` (storage at `list+8`, count `list+0x10`,
  changes `list+0x14`; storage length at `storage+0x8`, room at `storage+0xC`, elements from
  `storage+0x28`). A `NearHook` (first 13 bytes) on `_EVENTS_UI_NOTIFY_ARRAY_CLEARED` (handler
  `0x044CC860`) sees `&home+0x28` and opens the window. A `NearHook` (first 14 bytes) on
  `_CREATE_LOCALIZED_TEXT` (handler `0x037589B0`) sees the `0xA7853678` card text the script creates
  immediately after the grid and closes it; the hash is accepted in any of the three arguments.
  Nothing is allocated at any other time. A home registration never closes an open window: the script
  can clear the grid before it registers the (new) home on a reopen, and that clear is the only fill
  start available. A new home only marks every tracked app not-yet-added, so the pending app lands in
  the new grid at the fill end. An app added while the phone is closed stays tracked until the next
  clear + fill end. The unregister clears the window and the added flags.
- **Grid length.** The stock grid's storage length equals its used count (14 slots in room 16), not
  its capacity. Appending must only require `count < room`; the old `count < length` test refused
  every append to a filled grid, so the app stayed tracked but never landed. The append also grows
  `storage+0x8` to `max(length, count+1)` before the item allocation, so the parked element stays in
  the collector's scanned range.
- **Diagnostics.** The fill logs `grid clear field=... home=...` (and a near-home mismatch when the
  clear is on another field), `fill end args=...`, one `text during fill args=...` line per distinct
  call while the window is open, `app add id=... home=... pending fill=active|closed`,
  `app add id=... landing count=... room=... length=... template_icon=0x...`, `app add id=... landed`,
  and `app add id=... write failed at <step>` (step names: `grid read`, `grid full`, `wrapper alloc`,
  `wrapper park`, `array length`, `item alloc`, `live wrapper read`, `item fields`,
  `wrapper fields`, `field notify`, `item verify`, `count write`, `append notify`). The `landing` line
  prints the counts the append is about to write and the stock icon it clones.
- **Item layout (0x5E564F80, 0x20 bytes).** `+0x0` u32 app id (joaat of the name),
  `+0x4` u32 label text hash, `+0x8` u64 icon asset key (TxdStore/asset-override key, not a
  dictionary/texture pair or a text handle), `+0x10` u8 red-dot badge, `+0x11`/`+0x12` two bools not
  read by the UI. The rest is copied from the template. The stock keys are answered by the title's
  own asset table, so they need no gate. A picture of ours is the same kind of key and needs the
  picture gate (ready test and natural size), which this build leaves off; until then a custom icon
  may draw blank while the stock clone is visible.
- **Template.** The wrapper class must be `0x3300F2B0` and the item class `0x5E564F80`. The template
  is the last grid element that has a non-zero stock icon key (falling back to the last valid
  element), so cloning a trailing blank/dot element cannot make our app invisible. The wrapper class
  flags at `+0x6C` must show no finalizer or value-class bits, which is what keeps `new` in the
  nursery.
- **Write.** `new` is `0x1407CD470` (`new(out, class)`, whole prologue checked). The wrapper (the
  array's own element class) is allocated first and parked in `storage[count]` with the array store
  `0x143DFDBB0` (past the count, invisible). The item is allocated next; storing the item there first
  would make the collector scan it as a wrapper. Every address is re-read from the home object after
  each `new` because the heap may move; the live wrapper and item are read back from
  `storage[count]`. The template's 0x20 field bytes are copied, then the id (`+0x0`), label hash
  (`+0x4`), icon key (`+0x8`) and dot byte (`+0x10`, 0 for ours) are written. The wrapper's `+0x8`
  item and `+0x10` word (0 in the grid) are set, then the item is verified in the array by id before
  the count is committed.
- **Tell the UI.** Notifies in the script's order: item `+0x0`, `+0x8`, `+0x10`, `+0x4`, then count
  and changes +1, then `_EVENTS_UI_NOTIFY_ARRAY_APPENDED(&home+0x28)`. The four field notifies use
  `0x141517F10`; append uses `0x1444D1310`; all under the scripts' UI lock.
- **Bounds.** The list is not grown: `count < room` (the title's grid is 14 in room 16) and room is at
  most 64; the storage length is raised with the count, never used as a second capacity bound. The
  template scan is bounded by count (at most 64). `new_array` `0x140AEB590` is byte-checked but not
  called. `_REGISTER_TYPE` is not called (the script registers the type and fields at each open), and
  no GC handle is made (the notify makes its own). At most 8 apps of ours are tracked.
- **API.** `phone.app_add(name, label?, icon?)` returns a stable synthetic id (`0x4C415001..`) and
  deduplicates by `joaat(name)`. The label is a text-hook hash. The icon is a `picture_load` key the
  asset override answers; when it is 0 the template's stock icon key is kept, so the app draws a stock
  icon instead of an empty cell or a lone badge. The dot is 0. While the phone is open it returns
  `OK` (the app is queued and lands at the next grid clear); while the phone is closed it returns
  `UNAVAILABLE` and keeps the app for the next open. `phone.app_remove(id)` untracks it and, when the
  live list still holds that id, moves later elements down, nulls the last slot, decrements
  count/increments changes and calls `_EVENTS_UI_NOTIFY_ARRAY_REMOVED_AT` (`0x145E526E0`). It only
  ever removes a wrapper whose item id is ours.
- **Crash risk.** This is the first core path that writes the title's script heap. It is not run in
  game. Every write is gated by the home class/name, the wrapper and item class type hashes, list
  bounds and null checks, and the whole fill runs under the fault guard; one fault turns the phone
  surface off until restart. A wrong pointer that is still writable could corrupt a live script
  object rather than fault, so the class and bounds checks above are the real safety line. The home
  object is old and stable across openings per the handbook, but a collection could move the list
  storage; that is why every step re-reads it. Do not hold a pointer from one tick to the next.

## Radio

`radio.station_add(label, pictureKey?)`, `radio.station_remove(id)` and `radio.tile_set(id, pictureKey)`
are implemented, byte-checked and fake-tested, not yet run in game.

- **The wheel draws from the audio registry, not the parsed `StationList`.** The wheel reads
  `audRadioAudioEntity` at `[image_base + 0x0AB5CDF8]`: a 256-entry pointer table at `+0x40`,
  u32 station count at `+0x840` (stock `141`) and u32 unlocked count at `+0x964` (stock `22`).
  Only indices below `unlocked` draw, and appending past `unlocked` never draws. `radio.station_add`
  therefore builds a station object the way the working radio mod does and **replaces a visible
  stock slot**, leaving `count` and `unlocked` unchanged:
  - the first add replaces index 20 (WKTT), each further add walks down (19, 18...), so up to 21
    custom stations use distinct broadcast slots;
  - read the replaced stock station, copy its 80-byte descriptor from `station+0x360`
    (class id `+0` must be `0x10`, category bits `flags & 0x3C` must be `0` — i.e. a visible
    broadcast slot — and the key `+0x8` non-zero);
  - allocate the descriptor copy and a `0x660`-byte station through `0x14F97130`, then call the
    constructor `0x141984410` (station, descriptor) and initializer `0x14242ECB0` (station);
  - hold the title lock (`[0x14AAD44E0]` with `0x140004B40` / `0x144D9DAB0`), re-check the
    manager, count, unlocked and slot pointer, then write `table[slot] = station`. `count` (141)
    and `unlocked` (22) are never changed and no write leaves `table[0..count)`.
- **Byte checks before any write:** the registry's allocator, constructor, initializer, lock and
  unlock are byte-checked as their own 5/5 table; the manager global must be inside the image; at
  publish time `count == 141`, the chosen slot is below `unlocked`, every `table[0..count)` pointer
  non-null, and the replaced station's metadata class id is `0x10`. A mismatch answers
  `NOT_SUPPORTED` and writes nothing; a fault turns radio off until restart.
- **Display name:** the descriptor's key (`+0x8`) is our text-hook hash while the page/text hook is
  active (`page_ready`). If the text hook is not installed, the replaced stock station's own key is
  kept so a visible label is guaranteed. This assumes the wheel's label lookup is the title text
  lookup the hook detours; that is the one live-run unknown. If a real run shows a blank or hash
  label, keep the stock key (or a known visible stock hash such as WKTT `0x8AA15692`) as the
  documented fallback; the station itself still draws because the registry slot is published.
- The parsed `StationList` hook (`0x15B23F90`, vtable `0x1461DA110`, storage `+0x8`, u16 count
  `+0x10`, room `+0x12`) still caches the title's `0x18`-byte entries and rebuilds a table of ours
  inside `runtime.radio_stations`. It is our bookkeeping and id/duplicate source, **not** the wheel's
  draw source; the old storage is never modified or freed. Its reader `0x2462970` is byte-checked but
  not called.
- Bounds: at most 16 stations of ours and 21 replaceable visible slots (indices 20 down to 0, 64
  parsed entries, 141 registry entries — never past `count`); a full table or allocation failure
  refuses the add and rolls back. A duplicate label returns the existing station id.
- Known limits: a published station takes over a stock broadcast station's wheel slot (WKTT first),
  `station_remove` clears our list and the parsed table but cannot safely unlink a published
  registry slot, and `tile_set` updates only parsed entry fields, so a removed station and a
  changed tile still show the published registry object until restart. Audio for a new station is
  not implemented (the decoder does not know its samples), so a live press can select the station
  but stay silent.

`radio.station()` / `radio.genre()` read-only paths are unchanged.



`vise.gameui` exists whenever the plugin loads, even with no bridge (offline). Calls then return
`false, "game ui bridge unavailable"`.

```lua
vise.gameui.available() -> boolean
vise.gameui.status() -> string

vise.gameui.notice(kind, title, body?, picture?, seconds?, answers?) -> id | false, reason
vise.gameui.cancel(id) -> true | false, reason
vise.gameui.hud(type, title, body?, picture?, seconds?, answers?) -> id | false, reason
vise.gameui.hud_poll(id) -> choice (0..4) | false, reason

vise.gameui.prompt(desc) -> id | false, reason
vise.gameui.prompt_pressed(id) -> boolean | false, reason
vise.gameui.prompt_hide(id) -> true | false, reason

vise.gameui.group(heading, choices) -> id | false, reason
vise.gameui.group_poll(id) -> choice (0..4) | false, reason
vise.gameui.group_close(id) -> true | false, reason
vise.gameui.page(heading, body, buttons, priority?, background?) -> handle string | false, reason
vise.gameui.page_update(handle, heading?, body) -> true | false, reason
vise.gameui.page_poll(handle) -> slot (1..5, 0 none) | false, reason
vise.gameui.page_close(handle) -> true | false, reason

vise.gameui.picture_load(path, name?) -> key string | false, reason
vise.gameui.picture_release(key) -> true | false, reason
vise.gameui.picture_bind(asset_key, picture_key) -> true | false, reason

vise.gameui.phone.app_add(name, label?, icon?) -> id | false, reason
vise.gameui.phone.app_remove(id) -> true | false, reason
vise.gameui.phone.reminder_add(title, body?) -> id | false, reason
vise.gameui.phone.message_send(thread, body) -> id | false, reason
vise.gameui.phone.feed_post(title, body?, picture?) -> id | false, reason
vise.gameui.phone.wallpaper_set(picture) -> true | false, reason
vise.gameui.phone.picture_set(picture) -> true | false, reason

vise.gameui.pause.row_add(label) -> id | false, reason
vise.gameui.pause.row_remove(id) -> true | false, reason
vise.gameui.settings.section_add(name) -> id | false, reason
vise.gameui.settings.section_remove(id) -> true | false, reason
vise.gameui.settings.row_add(section_id, label, kind?, value?, on_change?) -> id | false, reason
vise.gameui.settings.row_remove(id) -> true | false, reason
vise.gameui.settings_row_poll(id) -> value, changed

vise.gameui.radio.station_add(label, picture?) -> id | false, reason
vise.gameui.radio.station_remove(id) -> true | false, reason
vise.gameui.radio.tile_set(station_id, picture) -> true | false, reason
```

`kind` is `"tip"`, `"toast"`, `"banner"`, `"big"`, `"card"` or `"choice"` (or 0..5). `hud(type, ...)`
takes the title's raw HUD type (0, 1, 3, 4, 6, 7, 8, 11, 12). `answers` is an array of up to four
strings, used by `choice`/type 7; each becomes a prompt. Picture keys are 64-bit; pass them as a
decimal or `0x` string (a Lua number loses precision above 2^53). `picture_load` returns a `0x`-hex
string key; if pictures or decoding are unavailable it returns `false, "not_supported..."`. A stub
returns `false, "not_supported"`.

Examples: `scripts/examples/game_ui_notice.luau` posts a tip and a prompt;
`scripts/examples/game_ui_picture.luau` loads the 2x2 quadrant picture, posts a card and releases it.

## Threading

HUD posts and prompt calls run on the game's script thread, which is the thread VISE ticks on inside a
script. A call from the render/UI thread (for example a `vise.ui.on_hud` callback) returns
`VISE_ERR_UNAVAILABLE`; it is never queued and never run late. Title VM objects are never mutated off
that thread.

## Phases

1. **This phase:** C ABI and Lua bindings; HUD types 0/1/3/4/6/7/8/11/12 with cancel and answer polling;
   prompt-manager prompts; groups as prompt-per-choice; byte-checked address table; stubs for the
   remaining surfaces.
2. **Pictures:** card pictures are in. Banner picture pairs and the asset override (phone/radio
   asset-key tiles) remain; those need the type 0 slot layout and the asset-table override hooks.
3. **Pages:** the alert page and its text hook are in. A movie page would need the movie-view path.
4. **Phone:** M0 (wallpaper) and M1 (one grid app) are in: the home object is found by its binding
   command and the grid is written only inside the script's fill window. Reminders, WhatUp and the
   feed need the same guarded writer with their own item classes; the page-object list is not touched.
   Asset pictures are ready.
5. **Pause/Settings:** in. The pause list's layout source is edited before the parser; Settings rows
   are lent bool switches on Display. The lent-switch limit (no link-row action) is documented above.
6. **Radio:** station table and tile picture are in; audio for a new station remains.
7. **Profile:** move the address table into `hooks.game_ui` with `locate` patterns.

If a live run shows the type 7 rows can be made to draw, the prompt-per-answer path can become a
fallback; the rows stay empty until then.

## Files

- `core/include/vise/game_ui.hpp` — C ABI.
- `core/include/vise/game_ui_runtime.hpp` — core-side runtime (not part of the plugin ABI).
- `core/src/game_ui.cpp` — address table, notice builder, prompt path, groups, picture gates, text
  hook, pages, stubs.
- `core/src/core_dll.cpp` — install check, hooks, log, Lua bridge binding.
- `plugins/luau/include/vise_luau.h` — `vise_luau_set_gameui_bridge`.
- `plugins/luau/src/plugin.cpp` — `vise.gameui` tables.
- `hosts/test-host/game_ui_tests.cpp` — fake-game notice/types/prompt/group/picture/text/page tests.
- `scripts/examples/game_ui_notice.luau` — Lua notice/prompt example.
- `scripts/examples/game_ui_picture.luau` — 2x2 quadrant picture card example.
- `scripts/examples/game_ui_quadrants.png` — red/green top, blue/white bottom test picture.
- `scripts/examples/game_ui_page.luau` — alert page with A/B polling example.
- `scripts/examples/game_ui_phone.luau` - wallpaper + one grid app, with a retry and an offline/no-bridge path.
- `scripts/examples/game_ui_radio.luau` — station add/tile/remove with a clear NOT_SUPPORTED/offline path.
