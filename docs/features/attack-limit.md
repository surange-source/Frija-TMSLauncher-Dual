# Attack limit

`AttackLimit` lets the total weapon attack, magic attack and both defenses of the player and of monsters go beyond 1999, and accuracy and avoidability of the player beyond 999. TMS113 and TMS121. Frija-v113 has no limit for attack either: if the client counts more than the server, normal hits are taken for cheating and lead to a ban.

- The client limits weapon attack in three places, magic attack in four and each defense in two. Each stat of a monster is limited twice, when `Mob.wz` is loaded and in the damage formula.
- Accuracy is limited in four places and avoidability in three. Accuracy and avoidability of monsters keep their limit of 999 in the same formulas, otherwise some would become harder to hit.
- The client limits the chance to avoid a weapon attack to 80%, thieves 95%, however high avoidability is. It has no such limit for a magic attack, so `IsMagicAvoided_Hook` adds the same one. It compares the random number the client has already used, so chances below the limit stay as they were; a second random number would lower them.
- A hit of a monster stops at 357,913,941 (`dMonsterCap`). Chakra (4211001) then multiplies it by up to 300%, which is just below 2^30. From there on `DamageCap` would take it for a code, so don't raise it.
- The client multiplied this damage with percentages in 32 bits in 12 places, some already too small for 3 million. `kMultiplications` makes the products 64 bits. Damage to a puppet has no cap at all.
- `MAX_DAMAGE_TAKEN` in `PlayerHandler.java` of Frija-v113 must allow it, anything above counts as cheating.
- The client calculates the damage the player takes, and the server doesn't use defense. The result is at least 1, however high the defense is.
- Magic damage grows with the square of magic attack, and summons with magic damage use the magic attack of the player.
- At `0x00785C05` only the jump may change: the code for the other stats below it compares with the same register.
- The client turns a result into an integer with `_ftol` and keeps the low 32 bits. The attack range stops at 2,147,483,647 instead of starting over, and the damage that a critical hit multiplies is kept as a float.
- The attack of one item is a signed 16-bit value in packets, so 32,767 is the highest.
