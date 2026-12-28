# Melee swing

`MeleeSwing` lets bows, crossbows, claws and guns shoot at a monster next to the player. TMS113 and TMS121, switched by `NoMeleeSwing` in `Hook.ini`; nothing is hooked when it is `false`.

- The client tries every shot as a swing first (`CUserLocal::TryDoingMeleeAttack`) and shoots only if that returns 0. `Swing_Hook` makes it return 0 when a monster is in reach, at the point where the swing is decided. Don't skip the whole function: mortal blow is rolled in it.
- A normal attack keeps mortal blow. A skill skips it, so the skill is always the one that was pressed.
- The shot starts at the player (distance 0). If its area misses, the monster that the swing would have hit is the target.
- The packet must still hold the distance of the client. Frija-v113 reads it as `AOE` and takes no arrow or star if it is 0.
- Without ammunition or while lying down the client swings without trying to shoot. This is unchanged.

## TMS121 differences

- `TryDoingMeleeAttack` has 13 parameters, which is `this` plus 12 stack values (TMS113 has 8 including `this`). `SkillMelee_Hook121` and `CUserLocal__TryDoingMeleeAttack121` must declare exactly 12 stack parameters. An extra trailing parameter makes the `__fastcall` hook clean 4 bytes too many; after the call in `DoActiveSkill_ShootAttack` (`0xADC804`) the stack is off by one DWORD and the function returns into stack data, which hangs the client on every skill attack even without a monster. All three skill call sites (`0xAACE86`, `0xACA4D6`, `0xADC804`) push 12 values.
- The frame of `TryDoingMeleeAttack` moved: the swing count is at `[ebp - 0xA44]`, the first monster at `[ebp - 0x984]`, the no-monster clean-up at `0xAB5AD4` and the swing continuation at `0xAB5D6E`.
- `CMobPool::FindHitMobInTrapezoid` has 7 stack parameters and its two calls are `0xABC9B6` / `0xABC9F2`; `COutPacket::Encode1` is at `0x406CBA` and the range call at `0xABF8A9`.
