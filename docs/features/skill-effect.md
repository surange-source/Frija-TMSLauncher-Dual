# Skill effect opacity

`SkillEffect` decides who owns an effect, `Gr2D` draws it with a smaller alpha and `SysOpt` has the two sliders. TMS113 and TMS121 (`kSkill113` / `kSkill121` in `SkillEffect.cpp`).

- The alpha is scaled while `Gr2D_DX8.dll` draws the layer (`LayerAlpha_Hook`). Don't scale the `alpha` argument of `LoadLayer`: fading and the `a0`/`a1` of every picture write the same value again.
- A layer counts if its path starts with `Skill/`, except `Skill/MobSkill.img` and `/summon/`. Level up, item effects and weapon afterimages aren't in `Skill/`, so they keep their look.
- The owner is the `Scope` in which the layer is loaded, the player by default. Code that runs for another character opens a scope with `bOthers`.
- Bullets, falling objects, explosions, chain lightning and monster hit effects load their layers in a later update. Their list node is remembered in `AddTail` and looked up in the update, so a new kind of delayed effect needs both hooks.
- Effects whose packet has no caster, such as the status icon of a skill on a monster, count as the player's.
- The layer destructor must stay hooked, otherwise a new layer at the same address gets the opacity of the old one.
- `kGlyphs` in `SysOpt.cpp` holds the pixels of SimSun with a height of 12. The parent window has to invalidate the text itself, because a slider only redraws its own rectangle.

## TMS121 differences

- `CMob::LoadLayer` takes one more stack value than in TMS113: six DWORDs in TMS113 (result, `Ztl_bstr_t`, int, long, long, int) but seven in TMS121 (result, `Ztl_bstr_t`, int, long, long, long, long). Each version has its own trampoline (`_CMob__LoadLayer113` / `_CMob__LoadLayer121`) and hook, and `CMob::Update`'s two hit effect call sites jump to `LoadHitEffect113` / `LoadHitEffect121`. The extra value must be forwarded so that `__fastcall` also cleans it; a shared six-value hook left ESP 4 bytes too high after every hit effect and `CMob::Update` crashed on the next layer (`0x007256AC` reading null). Don't merge the two hooks back together.
- In TMS121 the bullets are `CBullet` objects of one list: `NormalBullet` and `MagicBullet` share `AddTail` and `CallUpdate`, so only `CBullet` is hooked. Their effect path is at `+0x3C` and `+0x48`; `PrepareBulletLayer` is told which one by the vtable `0x00CAAE5C`.
- The affected area layers moved to `AFFECTEDAREA+0x40` (`dwOwnerID` stays at `+0x08`), and the makers are `MakeLayer_Fog` and `MakeLayer_Fog_OneTile`; all three and four call sites are rewritten.
- `CConfig`'s global options key is at `0x11C` and `CUser`'s character id at `0x1704` (the same values as in `DamageNumber.cpp`).
- `Gr2D::HookLayer` for TMS121 uses the `Gr2D_DX8.dll` RVAs `0x2D400` (layer vtable), `0x6C4F` (layer destructor) and `0xD9A1` (alpha check); the hidden branch is still `0x5FD` bytes behind the alpha check.
