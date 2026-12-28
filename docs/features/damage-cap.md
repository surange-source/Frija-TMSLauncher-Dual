# Damage cap

`DamageCap` lets a hit go beyond the original 199,999 and beyond a 32-bit integer. TMS113 and TMS121.

- The client keeps damage in a signed 32-bit integer everywhere, so a higher value is a code: below 2^30 it is the damage itself, above it is an exponent and a mantissa, and `0x7FFFFFFF` is exactly the cap. Codes are positive and in order, so the comparisons of the client and the critical bit in packets still work. `DamageCode.java` in Frija-v113 must use the same format.
- Never calculate with a damage value of the client without decoding it. The client does so in four places: shadow partner (twice), the Aran attack that gets weaker with every monster, and `0x00766523`, where some skills (3101005, 3201005, 3221001, 2221006, 5121002) multiply every hit by a factor per monster. All four are patched.
- The server announces the cap with opcode `0x7D01` (`DAMAGE_CAP` in its `send.ini`), on entering a channel and after every change. `ProcessPacket` is hooked for it. Before that, damage is a plain number and the cap is `Config::MaxDamage`.
- The cap is the double at `0x00B1CE28`, but don't change it there: damage from monsters uses it too. The operands that belong to the player's attacks are redirected to `dCap`.
- Snipe keeps its 199,999 minus a random number, otherwise it would always hit for the cap. Meso explosion never had a cap.
- `Effect_HP` formats the number, so it is decoded there. Its digits fit 15 characters.
