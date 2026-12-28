# Damage numbers

`DamageNumber` hides the numbers and misses of one owner, and `SysOpt` has the two check boxes. It works on TMS113 and TMS121.

Enabled again and retested in game on TMS121 (2026-12-23): skill attacks show the numbers and misses, unchecking 個人傷害 in the system options hides them, checking again shows them, with no hang or crash. The missing numbers seen earlier came from the two hook signatures below, not from the addresses.

- All addresses and offsets are selected by `ClientVersion` (`kDamage113`/`kDamage121` in `DamageNumber.cpp`). An unknown version falls back to the TMS113 table and fails `CheckClient()`.
- `CMob::OnHit` takes 13 arguments on TMS113, but 14 on TMS121 (`bZigZagDamage` is the last one). The hook must use the matching signature for each version; a mismatched `__thiscall` argument count leaves the stack shifted after the call and crashes the client when a monster is hit.
- `CMob::ShowDamage` takes an extra argument on TMS121, and the two `MakeIncDecHPEffect` variants are selected per version as well.

- Every number goes through `Effect_HP` or `Effect_Miss`. Their hooks skip it if the owner of the current `Scope` is hidden. Without a scope the owner is the player. Healing (color 1) is never hidden.
- "Own" is the damage the player and their summon deal and take.
- The client's packets don't say who caused the damage of a status or of `CMob::OnDamaged`. The Frija-v113 server adds it behind the last field, where the client never reads: `DamageCasterTail.java` there and `GetCasters` here must keep the same format and mark.
- Without the mark it is a guess: the damage of a status is the player's if they have the skill that caused it, and `CMob::OnDamaged` is somebody else's, except for shadow web with the same skill check.
- The row is measured in pixels: the field is y 392-419 of the background, box and text are y 400-411. Both options together are x 93-251, centered on x 172, the thumb of a slider at 50%. `kLabelGlyphs` holds the SimSun pixels of the labels.
