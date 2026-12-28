# Damage skin

`DamageSkin` draws the damage on monsters with the pictures of `Effect/DamageSkin.img` in `Effect2.wz` (the structure of newer clients).

Enabled again and retested in game on TMS121 (2026-12-23) with `Effect2.wz` present: with a temporary default skin id of 1 the numbers and misses render with that skin's glyphs (RegisterOneTimeAnimation duration 0) without hanging. The shipped default stays 0 (original look); a server that announces skins (opcode `0x7D02`) or a non-zero `DamageSkinID` in Config.h makes the player use that skin.

- The client addresses are selected by `ClientVersion` (`kAddresses113` and `kAddresses121` in `DamageSkin.cpp`): `PcCreateObject` function pointer `0x00BF5ED0` (TMS121 `0x00DA9E10`), `IWzGr2D` pointer `0x00BF66FC` (TMS121 `0x00DAAA78`), `IWzGr2D::CreateLayer` vtable slot `0x60` (TMS121 `0x64`), and `CAnimationDisplayer::RegisterOneTimeAnimation` `0x004365D3` (TMS121 `0x0043C327`). The TMS121 registration function takes a third `duration` argument; pass `0` because the animation frames are already inserted in the layer. An unknown version falls back to the TMS113 table and fails the prologue check.

- The server announces the skin of a character with opcode `0x7D02` (`DAMAGE_SKIN` in its `send.ini`): character id and skin id. It has to do so with every spawn, also for 0, because the last value of every character is kept. `DamageSkinID` is only the player's skin before the first packet.
- `DamageNumber` calls it, only for the two calls in `CMob::ShowDamage`. Damage taken and healing keep the original look. `Scope` holds the character id, so an unknown caster has the original look as well.
- Every character of a number is a layer that uses the pictures of the skin directly. Don't draw a number into one canvas like the client does: that took 25 times as long with animated pictures.
- The digits are placed on their origin, which is at the bottom in most skins and in the middle of others (`nBelowOrigin`). Frames of different size are copied to the same size once, when the skin is loaded.
- The units are in `NoCustom/<set>`: 0-2 are 十百千, 3 萬, 4 億, 5 兆. A skin without 3 and 4 shows plain digits.
- A skin is loaded once, when it is announced, and kept for the session. The client never frees a picture it has read, so releasing a skin doesn't help. A skin takes 2 to 3 MB, and after `kMaxSkins` (100) the client draws the others itself until it is restarted.
- `IWzGr2D` in `com/gr2d.h` doesn't match v113/v121, `CreateLayer` is at +0x60 on TMS113 and +0x64 on TMS121. The interface of the layer matches.
