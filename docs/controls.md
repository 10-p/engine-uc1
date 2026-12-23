# Controls

Unreal Championship is played with a game pad, which works exactly as on the Xbox. The keyboard and the mouse
give the first player the same commands.

## Game pad

A pad takes the first free port (1 to 4) when it is connected. In the menus, every pad drives the menus. In a game,
each pad drives its own player. A modern pad's buttons stand for the Xbox controller's:

| Xbox | Modern pad | Key | Command |
|---|---|---|---|
| A | A / Cross | `Joy1` | Jump |
| B | B / Circle | `Joy2` | NextWeapon |
| X | X / Square | `Joy3` | PrevWeapon |
| Y | Y / Triangle | `Joy4` | VoiceMenu |
| Black | right shoulder | `Joy5` | ShowScores |
| White | left shoulder | `Joy6` | ShowPersonalStats |
| left trigger | left trigger | `Joy7` | AltFire |
| right trigger | right trigger | `Joy8` | Fire |
| D-pad up, down, left, right | D-pad | `Joy9`-`Joy12` | MoveForward, MoveBackward, StrafeLeft, StrafeRight |
| Start | Start / Menu | `Joy13` | ShowMenu |
| Back | Back / View | `Joy14` | NextFreeVoiceChannel |
| left stick click | left stick click | `Joy15` | Jump |
| right stick click | right stick click | `Joy16` | CenterView |
| left stick | left stick | `JoyX`, `JoyY` | strafe, move |
| right stick | right stick | `JoyU`, `JoyV` | turn, look up and down |

- **Triggers:** a trigger counts as pressed past 30 of its 255 steps of travel.
- **Held buttons:** a held button repeats after 0.2 s, then every 0.1 s.
- **Sticks:** the bindings' own dead zone (0.4 of the travel) applies, and there is no other.
- **Dodge:** a double tap on the D-pad dodges. The stick does not.
- **Rumble:** the pads rumble for the game's events. It needs the game's vibration option and
  `[SDL2Drv.SDL2Client] PadRumble=True` (the default). In the browser it needs a browser that gives the pad its
  vibration (Chrome, Edge).
- **Lost pad:** if a player's pad is unplugged, that player's "controller lost" menu opens until the pad is back. The
  first player is an exception: the menu opens only if the pad, not the keyboard, was used last, and Escape or Enter
  closes it.

## Keyboard and mouse

The keyboard and the mouse belong to the first player. Their keys run the pad's commands, so a key does what the
pad button with that command does.

| Keys | Command |
|---|---|
| W, Up | MoveForward |
| S, Down | MoveBackward |
| A, Left | StrafeLeft |
| D, Right | StrafeRight |
| Space | Jump |
| left mouse button | Fire |
| right mouse button | AltFire |
| mouse wheel down, E | NextWeapon |
| mouse wheel up, Q | PrevWeapon |
| 1 to 9, 0 | SwitchWeapon 1 to 10, the weapon of that group (no pad button has it) |
| V | VoiceMenu |
| F1, Tab | ShowScores |
| F2 | ShowPersonalStats |
| middle mouse button, End | CenterView |
| B | NextFreeVoiceChannel |
| Escape | ShowMenu |
| `~` | the console |

The movement keys give the D-pad's values, so a double tap dodges as on the D-pad.

### The mouse turns as the right stick

In a game the mouse is the first player's right stick. Its motion goes through the same `JoyU`/`JoyV` bindings and
the same look settings as the pad. These settings are in `[SDL2Drv.SDL2Client]`:

| Key | Default | What it does |
|---|---|---|
| `MouseLook` | `True` | The mouse turns the view. `False`: it does not. |
| `MouseLinear` | `True` | Each mouse count turns the view `MouseDegreesPerCount` degrees at the default field of view, whatever look curve and LOOK X / LOOK Y SENSITIVITY the player chose and however fast the mouse moves: a flick turns past the pad's fastest turn. `False`: the mouse's speed tilts the stick, fully at `MouseStickCounts` counts a second, and the look settings apply as to the pad. |
| `MouseDegreesPerCount` | `0.08` | The turn per mouse count with `MouseLinear`. |
| `MouseStickCounts` | `3000` | The mouse speed that tilts the stick fully without `MouseLinear`. |
| `MouseSmoothing` | `0` | Seconds over which the mouse's speed is averaged (0: none). |

The console (`~`) changes one at once and writes it into `UC.ini`: `set SDL2Client MouseDegreesPerCount 0.1`.

### In the menus

| Keys | What they do |
|---|---|
| Up, Down, Left, Right | move the focus, as the D-pad does |
| Enter, Space | A |
| Escape | back, as B does |
| Q | X ("X: OPTIONS", "X: HOST GAME"), the key that is X in play |
| V | Y, the key that is Y in play |
| mouse buttons | select the focused item |
| mouse wheel | scroll |

Enter and Space are A, so a page that asks for A (the first start's "A: CONTINUE") goes on with them.
`[SDL2Drv.MenuPadKeys]` makes more keys act as pad buttons in the menus: BackSpace as B, Q and Delete as X, V and Insert
as Y, Tab as Start (a line there for Enter or Space maps it to another button). BackSpace still erases in a text
field, and on the on-screen keyboard's pages every key stays a key. `[SDL2Drv.SDL2Client] MenuPadKeys=False` turns
these off (Enter and Space then select only what has the focus).
The game shows no mouse pointer.

### Team orders

In a team game VoiceMenu (Y, V) opens the order panel for four seconds. The game runs on, and until the panel closes
these keys pick an entry instead of doing what they do in play:

| Entry | Pad | Keys |
|---|---|---|
| FREELANCE | A | Space, 1 |
| DEFEND (Team Deathmatch: FOLLOW; Double Domination: ATTACK A) | B | E, 2 |
| ATTACK (Team Deathmatch: none; Double Domination: ATTACK B) | X | Q, 3 |
| TAUNT | Y | V, 4 |

A key is a button of the panel when both have the same command in `[Engine.Input]`, so a rebound key moves with its
command; 1 to 4 are always the four entries. The key of ShowMenu (Escape) closes the panel and opens the menu, as Start
does. `[SDL2Drv.SDL2Client] MenuPadKeys=False` turns these keys off too.

## Split screen

- **Joining:** during a game, Start on a pad that no player has adds a split-screen player for that pad. It does not
  work in the menus.
  - The screen splits top and bottom for two players. With three, one player is on top and two below. With four,
    each player has a quarter.
  - The game decides how many players fit: four at most, fewer in some modes.
- **Keyboard and mouse:** they stay with the first player. Each pad drives only its own player.
- **Pads from player two:** with `[SDL2Drv.SDL2Client] PadsStartAtPlayerTwo=True` the pads take ports 2 to 4. The
  keyboard and mouse are then player one, and the first pad's Start adds player two. A pad used in the menus
  drives them without taking player one over, so its Start in the game still adds player two.
- **Detail:** split screen lowers the detail as the Xbox does. `SplitScreenFullDetail=True` keeps the single
  player's detail.
- **Wide windows:** each player's view widens with its own part of the window as the single view does, without
  stretching, but never wider than the whole window's view: the strips of two players show less of the height. Each
  player's HUD and menus keep the 4:3 shape they have on the Xbox, centred in that player's view.

## Rebinding

The bindings are in `User.ini`, section `[Engine.Input]`, one `<key>=<command>` line per key. A line can name any
command the defaults use (`Jump`, `Fire`, `MoveForward`, `CenterView`, ...) and the aliases listed at the top of the
section, such as `Turn180` or `Duck`. Changes take effect at the next start.

The game's controller configuration menu changes the pad buttons of the player who opens it, and keeps them in
that player's profile.

The defaults come from `DefUser.ini`, which is copied to `User.ini` only when `User.ini` does not exist yet. To
return to the defaults, delete `User.ini`.
