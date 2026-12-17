# Pet and Pet Target

**Stay recovery estimate** is off by default for Jug pet and Charmed pet. With Phoenix rules, a witnessed Stay on an injured pet starts a countdown marked ~. The Phoenix BST level sets the interval. The first expected heal is two intervals after Stay. Further countdowns require HP gains near the expected tick. Movement, damage, full HP, missed recovery, Fight, Heel, Leave, Reward, zoning and pet changes clear it. Edit Mode uses a static sample.

The Phoenix reference paths are `scripts/globals/job_utils/beastmaster.lua` (useStay), `scripts/effects/healing.lua` (onEffectTick) and `src/map/status_effect_container.cpp` (increment before callback). The server sets an invisible healing status with idle animation. No action is sent.

Shows pet-type resources, timers, recasts, effects and optional portraits. Pet Target has independent placement within the same family.

**Start in:** [pet_source.cpp](../../src/runtime/modules/pet/pet_source.cpp), [pet_module.cpp](../../src/runtime/modules/pet/pet_module.cpp).

**Keep intact:** Use pet generation/identity to clear stale observations on replacement or loss. Unsupported native effects remain unavailable. Preserve selected portrait clipping, frame ordering and text effects; pet-type timing uses shared server rules.

BST pets use the retained XIUI Lua jug-name database and monster flags to separate jug and charmed pets, including the native Ally flag. A confirmed Charm target overrides ambiguous flags for mixed pet jobs. Charmed pets use their own HUD style and Sic/Reward recasts.

Observe outgoing Charm before it resolves and capture player level, CHR and Charm+ gear. Only a successful Charm starts the estimate. If the outgoing action was missed, recover the attempt from the player's confirmed success on that mob. While estimates are enabled, use a `/check` from the past 30 seconds for the same player, zone, target and entity index, or send one targeted check. A checker addon may hide the level reply from chat. Read its original result and leave manual output alone. Suppress only XIUI+'s pending matching check output.

Familiar uses ability 24 and its successful result, retaining the 25-minute extension even if the level reply arrives later. Pet loss, character/job changes and zoning clear stale tracking. Loading with an already-charmed pet cannot reconstruct its earlier start time and leaves the lifetime unavailable.

Charm estimates default on. A versioned Charm-only migration updates the former off default; later explicit opt-outs persist. Lifetime visibility, jug preferences, placement and text profiles remain independent.

**Focused check:** `./scripts/check.ps1 -Name pet-hud` covers classification, Charm/check results, timing, Familiar, stale state, migration and shared Pet presentation. Use `pet-tabs` for configuration selection alone.

[Shared foundations](../foundations.md) · [Check commands](../../tests/README.md)
