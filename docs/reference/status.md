# Status Effects

Renders independent local Buffs/Debuffs and shared status strips/tooltips for other HUD modules.

When Debuffs follows Buffs, inherited Appearance and Text controls remain visible and read-only. The text profile selector stays available for inspection; disable Follow Buffs settings under General to edit the retained Debuffs styles independently.

Numpad + (every keyboard layout) or F (Compact layouts with XIUI+ chat) cycles chat → Buffs → Debuffs; Enter shares controller Confirm's native cancellation request. Right-click on a local effect cancels on the matching release over the same effect; `EffectAt` hit testing is independent of tooltips. Non-cancellable effects remain intact, with a chat message for keyboard attempts because keyboard browsing does not show the controller footer.

**Start in:** [status_effects_module.cpp](../../src/runtime/modules/status/status_effects_module.cpp), [status_strip.hpp](../../src/runtime/ui/status_strip.hpp), [status_durations.hpp](../../src/runtime/combat/status_durations.hpp).

**Keep intact:** Distinguish native timers from observed duration estimates. Do not fabricate arbitrary remote remaining time or unseen effects. Stable effect identities preserve inspection focus; hover/browsing never cancels an effect implicitly. Explicit local Confirm uses native cancellation flags and rechecks player/effect identity; remote inspection remains read-only.

The default countdown format uses whole hours (`5h`) from one hour, `MM:SS` under an hour and seconds alone at 60 and below, including estimated bounds. Buffs and Debuffs can use `MM:SS` throughout. Drawing, wrapping, hover and controller inspection use the same measurements.

**Focused check:** `./scripts/check.ps1 -Name status-snapshots`; display fixtures are in `tests/modules/status_display_checks.cpp`.

Cancellation: `xiui_chat_smoke --status-cancel-only` checks native requests with a fake packet manager and never removes live effects.

## Behavior

To hide the controller button hints at the bottom of the screen, turn off **Status effect controls** under **Appearance → Controller Focus**. The selection outline, effect tooltip and cancellation feedback remain visible.

XIUI+ uses the installed client's status icons, names and descriptions. Local countdowns come from actual client timers. Confirmed combat effects use the original XIUI duration database for estimated countdowns, identified in their hover tooltips.

Observed Protect, Protectra, Shell and Shellra casts on other targets use a 30-minute estimate. Monster self-buffs keep their own estimates. Native status artwork with a maximum alpha of 128 is normalized to full opacity before the row's opacity setting is applied.

### Your Buffs and Debuffs

- In **Buffs → General**, enable **Combine buffs and debuffs** to show both in game order in the Buffs window. The shared list uses the Buffs limit, timers, artwork and spacing. Splitting the lists restores the separate Debuffs settings and position.
- **Mouse tooltips** and **Keyboard and controller tooltips** are independent. **Tooltips above icons** keeps the description above the full grid when there is room, with a fallback below it. Turning off descriptions leaves selection and cancellation available.
- **Always show minutes and seconds** displays 90 minutes as `90:00` and 30 seconds as `00:30`. Leave it off for whole hours on long effects.
- **Appearance → Size & Position → Fixed icon grid** reserves the row width even when only a few icons are active. Use **Status icon spacing** between icons, **Status row spacing** between rows and **Padding** around the group.

Open **Status Effects** in configuration, or use `/xiuiplus statuses`, `/xiuiplus buffs` or `/xiuiplus debuffs`. The page selects **Buffs** or **Debuffs**. These are independent HUD modules: enable either, move each in edit mode, and adjust its width, icon size, columns, spacing, offsets and opacity separately.

Each group offers an icon limit and overflow count, separate icon/row spacing, countdown visibility, crowd-control-only countdowns, optional heading/container and separate heading, timer and tooltip text profiles. Zero columns wraps at the available width. **Timer placement** offers Below icon, Above icon or Over icon. Text → Timers X/Y offsets fine-tune the countdown without moving the icons.

Timer rows use the measured font height plus two pixels. Fixed grids reserve space for `00:00`, and longer timers fit within their cells. Automatic grids allow wider timers to expand the cells. Duration estimates keep their range and uncertainty markers.

Buffs and Debuffs reserve countdown space even when only permanent effects remain. This keeps icon spacing and wrapping stable as timers start and end. Turning off timers releases that space.

**Show preview**, under General, displays six sample buffs or debuffs and example countdowns in edit mode. The heading identifies preview content. Turning preview off shows actual effects or an empty-state label. Samples never enter gameplay data or render outside edit mode.

Debuffs → General → **Follow Buffs settings** inherits the Buffs icon, timer, text, heading and container settings as they change. Inherited controls display the Buffs values and are read-only in Debuffs. Position, width, enabled state and preview remain independent. Turning follow off restores the retained Debuffs settings; enabling it never copies over those preferences.

Shipped defaults use 12-pixel Buffs icons and white heading, timer and tooltip text with a stroke and no drop shadow. Debuffs follow Buffs styling; their position, width, visibility and preview remain independent.

Grouping uses effect-ID metadata shared with Party. It does not infer whether an effect is beneficial from its cancelability. Weakness is a debuff; food and Dread Spikes stay with buffs. Neutral and unrecognized effects remain visible with buffs.

### Party rows

Party/alliance **Text** settings also offer separate **Sync**, **HP values**, **MP values** and **TP values** profiles. Each controls its own font, size, colors, effects and offsets. Bar labels are the HP/MP/TP captions; values are the displayed numbers. TP styling applies to bars and number-only layouts.

**Jobs → Job placement → After name** is the default when job text is enabled. Jobs follow the displayed name, including its alignment and offsets. **Text → Jobs** styles job text; **Text → Zone** separately styles out-of-zone names. Changing Jobs placement, offsets or size leaves zone labels and their entry height unchanged.

Number-only TP shows the complete value and reserves enough width for four digits at the selected font/size, including the padding used by Left, Center and Right placement. **Cast placement → Replace name** starts the cast track at the name's actual position; its own X/Y adjustments apply relative to that name anchor.

**Text → Cast → Y offset** moves the cast label independently of the track; negative values move it upward. It does not change entry height or resource positions. **Jobs → Job icon X offset / Y offset** similarly moves either fixed or name-following icons without changing entry height, separately for Party and each alliance.

Effects belong to each party member. Sample effects appear only when status preview is turned on.

**Party → Status Effects → Preview status effects** explicitly shows sample buffs and debuffs while editing. It uses the selected ordering, placement, row visibility, limits and text styles. Sample countdowns follow the normal **Status timers** switches, so turning timers off hides them in the preview too. The Party heading identifies status preview content.

**Full party preview** controls whether six party entries appear. With it off, status preview uses the visible members, or one sample entry when the party is empty. Preview effects replace display copies only; leaving edit mode restores the actual native effects and timers.

Party → **Status Effects** provides left/right/inside placement and status-container controls. **Status order** offers:

- **Native order:** preserve the client's order in one combined layout.
- **Show debuffs first:** put harmful effects first, retaining native order within each group.
- **Show buffs first:** put buffs and neutral/unrecognized effects first, retaining native order within each group.
- **Split buffs and debuffs:** display two separate rows. Use **Selected status row** to edit Buff row or Debuff row independently.

Split rows have separate icon sizes, columns, horizontal icon spacing, vertical row spacing, limits, alignment, offsets, opacity, countdown options and tooltips, plus **Split row gap** between the buff and debuff groups. Party → Text exposes separate **Buff timers and details** and **Debuff timers and details** profiles. The measured row height includes both groups so the next party member starts below them.

Party defaults use split buff/debuff rows beside each entry, with 12-pixel icons, status containers off and countdowns off. Split-row size controls accept 10–48 pixels; other status strips retain their 12-pixel minimum.

For **only debuffs**, choose **Split buffs and debuffs**, select **Buff row**, and turn off **Show selected row**. Keep Debuff row enabled. Hide Debuff row instead for only buffs. The hidden row leaves no empty gap, and preview follows the same visibility choices.

The status page shows only controls for the selected mode: one combined set in Native/Buffs first/Debuffs first, or the selected row's set in Split. Size, limit, columns, timers and tooltips appear once. Container opacity/padding are shared and labeled separately from icon/countdown opacity. Combined status rows also have independent vertical spacing, and their timer text offsets work.

For the combined modes, **Status timers** optionally overlays real local countdowns inside the icons. Other party members have no native durations to display.

### Target and Enemy List

Their **Status Effects** controls set visibility, icon size, spacing, wrapping, limit/overflow, alignment, offsets, opacity and countdown presentation. **Unknown timer markers** can show `?` for a combat-observed effect with no usable database duration. Hiding a timer or marker only changes its presentation.

XIUI+'s effect database is the primary duration catalog for combat observations. A confirmed successful application starts its fixed countdown: Paralyze uses 120 seconds, Blind 180 seconds, and Blaze Spikes 180 seconds. Countdowns use plain labels such as `1:30`; the hover tooltip identifies an estimated duration. A later confirmed application refreshes the effect; damage, resists and no-effect messages do not. Observed wear-off, removal or death clears the effect immediately, even before the estimate ends. Estimated expiry clears the tracked icon too, preventing known mob buffs from remaining indefinitely when no wear-off message arrives.

Fixed spell, weapon-skill, ability, pet and additional-effect durations are embedded from the retained XIUI+ source snapshot. Per-effect fixed overrides are included; gear, merit, job-point and TP formulas and server overlays are omitted. Damage-only secondary effects are not inferred. Loading midway through a fight does not reconstruct an earlier application time. Target, Enemy List and Pet views share the same combat source; native local/party lists still determine which effects are actually present on those characters.

Target prefers a known native local/party snapshot, including an empty list, over combat history. Mob icons come from confirmed gain/removal observations; a damaging spell or weapon skill alone does not add an assumed effect.

Target mob-information groups have a stable anchor before the status grid. Gaining, losing or wrapping debuffs does not move behavior/link/detection icons. **Target → Cast Bar** draws the main target's cast as a separate bar immediately below HP, with its text centered on the bar. Width and paired X/Y offsets control that bar alone. **Cast position → Independent** enables its own draggable element and shared controller Movement; returning to Below Target retains the independent position for later. Cast starts, interruptions and completion do not change the positions of status icons, mob information or attached target views.

### Reading effect details

Hover an icon for its capitalized native name in bold, slightly brighter text, followed by its description. Estimated timers add the smaller note **Estimate: Effects may end early**. Effect IDs, remaining/unavailable-duration lines and combat-observation details are omitted. Tooltips fit their text up to 300 pixels wide, wrapping longer content. They render after HUD contents, stay within the viewport and yield to active configuration/input surfaces. Pointer hover and controller inspection use the same presentation.

Controller routes use the configured semantic bindings:

- Enter a Party row, then use **Next tab** to inspect its visible effects. **Actions** retains Tell composition.
- Enter Enemy List, then use **Actions** to inspect the focused enemy's visible effects.
- Use `/xiuiplus focus target`, `/xiuiplus focus buffs` or `/xiuiplus focus debuffs` for direct inspection, or choose an available group in `/xiuiplus focus`.
- Directions or previous/next tab move between effects. **Cancel** returns to the originating row or releases the standalone inspection surface.
- Keyboard: numpad **+** cycles chat → Buffs → Debuffs in every keyboard layout; **F** does the same in Compact layouts. Numpad + is reserved from the native window cycle while XIUI+ owns it.
- On your own Buffs/Debuffs, **Confirm** (normally A), keyboard **Enter** or a **right-click** on the icon requests removal of the selected effect when the client marks it cancellable. Right-click acts on the release only when it lands on the effect that was pressed. The effect remains visible until the server reports its removal. Held Confirm does not repeat the request; Cancel/B still leaves inspection.

Hovering and browsing never cancel an effect. Non-cancellable effects and remote party/enemy/target/pet inspection remain read-only. The normal game retains input outside deliberate XIUI+ focus. Cancellation uses the installed status resource's `CanCancel` flag from the [Ashita SDK](https://github.com/AshitaXI/Ashita-v4beta/blob/main/plugins/sdk/Ashita.h) and the native request used by Ashita's [debuff addon](https://github.com/AshitaXI/Ashita-v4beta/blob/main/addons/debuff/debuff.lua).

### What the client provides

During zoning or an incomplete login, the shared party source clears its transient records. Local and remote status snapshots must be initialized before use: zero-filled slots are unavailable, because effect ID 0 is KO and must not become 32 repeated icons. A real KO followed by empty-slot markers remains valid, as does an initialized empty list. Local invalid slot values also reject the snapshot. A validated `GetBuffs()` fallback can supply untimed effects while the paired status-icon/timer list is unavailable. Party, Target and Buffs/Debuffs all consume this shared result; there is no arbitrary post-zone delay.

Focused check: `xiui_config_input_smoke --status-snapshots-only`.

**Your character:** `IPlayer::GetStatusIcons()` and `GetStatusTimers()` provide paired IDs and real expiration timestamps. XIUI+ converts their 60Hz timestamps with the validated client clock already used by EXP. Missing, hidden, expired or unavailable timestamps produce no invented countdown. Repeated effects retain their own paired deadlines.

**Other party members:** the native party status snapshot provides up to 32 effect IDs per member, including high bits and member identity. It supplies no expiration timestamps. Party and Target retain estimates for observed Protect and Shell casts only while the corresponding party icons are present. Alliance members do not gain a fabricated status list or timers.

**Mobs and other entities:** the SDK exposes no complete arbitrary-entity buff/debuff list or remaining-duration container. XIUI+ uses confirmed combat observations and its imported duration catalog, clearing them on matching removal, death, lifecycle reset or estimated expiry. Joining a fight late or missing an observation can leave this list incomplete. Resource icons and descriptions do not prove an effect is active; an estimated deadline is not a server-provided expiry.

**Paralysis and Blindness:** their installed icon resources do not hide timers. Local-player countdowns use native expiries. Enemy timers use XIUI+ estimates after confirmed application; an observed removal clears the estimate immediately. Keep recast timing separate from effect expiry.

See [Status Effects](status.md), [Mob information data](mobinfo.md) and the [focused checks](../../tests/README.md) for current source ownership and validation. Automated checks do not cover in-game visuals, gameplay or physical controllers.

[Shared foundations](../foundations.md) · [Check commands](../../tests/README.md)

[Shared HUD scaling](hud-scaling.md) keeps element coordinates separate from screen input/overlay anchors. Edit grips use the shared scale gesture; preserve independent scale values when changing layouts or inheritance.
