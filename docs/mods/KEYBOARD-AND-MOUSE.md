# Keyboard and Mouse

[Mods](../MODS.md) > Keyboard and Mouse

These rows are on **Mods > Keyboard and Mouse** in the game. Every mod is off until you switch it on there.
How settings are saved, restarts and `mods.txt`: [How mods work](SETTINGS.md).

**Keyboard and Mouse**: the keyboard's keys (it is player 1's controller) and the mouse's
buttons. A row for each way the keys push the sticks and each controller button they press
shows its keys; press accept on it, then the new key (Escape cancels, except on the B
button's row; F1 to F12 stay hotkeys). A key another row had moves to the changed row's
old key. The last two rows, **Move Camera Closer** (= and keypad +) and **Move Camera Further** (- and
keypad -), zoom the camera closer to or further from the hero while held (issue #414); the
mouse wheel zooms too while playing, with or without Use the mouse. **Use the mouse** is the Mouse setting; then the left, right, middle and two side
buttons each walk toward the pointer, do nothing, or hold a controller button in a game (a
left click on a menu still clicks it). While you play with the keyboard and mouse, skills aim at the
pointer and take the enemy under it first (issue #588); with a controller, or while the hero walks with
no enemy under the pointer, they aim as the console does. **Hide Mouse Pointer** (setting `hide_cursor`, issue
#399; on by default) hides the mouse pointer over the game's window once you press a button or move a
stick on a controller, and shows it again as soon as the mouse moves or clicks (the F10
overlay menu always shows it); it works with or without Use the mouse.
**Reset keys and mouse** (pressed twice) puts them
back. Settings `keys` (the rows that differ, such as `a=f,b=escape+q,l3=none,zoomin=page_up`, keys by
SDL's names in lower case with `_` for a space) and `mouse_buttons` (such as
`left=walk,right=a,middle=x,back=none,forward=zr`). `src/host/keys.cpp`,
`src/mods/mouse.cpp`.

**PC-style Controls and HUD** (first row; setting `pc_controls`, issue 116): plays with the
keyboard and mouse the way the PC game does, and the HUD names the keys. It assumes no
controller: while it is on, the HUD stays PC-style whatever a controller does.

- Hold the left button on an enemy or the right button over the world to repeat a
  skill or channel it. Release to stop. A held attack moves to another enemy when you point at it. Opening F10 cancels the hold. Skills that
  require a fresh press still follow the game’s rules.
- Keys: **1** to **4** use the skills in the Skill 2 to Skill 5 slots, **Q** drinks a potion,
  **T** Town Portal, **Left Shift** target lock, **I** or **C** the inventory, **Tab** or
  **M** the map (M stays the Map Overlay's key while that mod is on), and **Escape** opens the
  game menu while playing, skips a conversation (even if a row has Escape), and closes the open
  screen, vendor window or map otherwise. Skills aim at the pointer: the hero turns to face it, the enemy under it is
  taken first, then one near that way, and a skill aimed at the ground lands on the pointer (as far as the skill
  reaches). If
  Mods: Controls moves a skill, the potion, portal or lock to another button, the key
  follows. The rows for B, X, Y, L, R, ZL, ZR, Inventory, Pause Menu and the right stick start
  with no key; a key you give one of them wins over the PC key.
- Keys in menus: **Q** and **E** go to the previous and next tab (L and R), **C** is Y (such as
  Character Details), **F** is X (such as Switch Hero or Dismiss), **Z** and **X** are ZL and ZR,
  **U** and **J** press the left and right stick, and **Backspace** is Minus. The hints name them.
  They do this only while a menu is open: Q is still the potion while playing. A key you gave a
  button's row is used and shown instead.
- Mouse (Use the mouse turns on with it): **left button** on an enemy turns to it and uses the
  primary skill; on a person, object or item it walks there and talks, opens or picks up; on
  the ground it walks there, all the way after a short click; in a conversation it goes to the
  next line. **Right button** uses Skill 6.
  Clicks on open screens click their buttons. The mouse rows' choices `attack` and `skill6`
  are these two.
- Screens (inventory, artisans, vendors, stash and the others built like them): a click on a
  slot icon of the ring opens that slot; a click on a tab at the top (Inventory, Skills,
  Paragon, Follower or Party, Quests, and the map's Zone, Act and World) goes to that screen, and a
  click on **[Q]** or **[E]** beside the tabs steps through them; a left click on an item selects it and a
  right click acts on it (equip, buy, craft: what A does). The hints at the bottom name the keys
  (**[Enter]**, **[Esc]**, **[C]** and so on), and a click on a hint does it. Dialogs, pop-ups and
  other text name the keys the same way; the rows of Mods: Controls keep the controller's
  pictures, as they are about its buttons. On long lists such as the game menu, the mouse wheel scrolls, and a
  click on the list's scroll arrows moves it a row. While a window is open over a screen (such
  as Change Difficulty over the game menu), the mouse works only that window.
- Game Settings (main menu) and Change Difficulty (game menu): a click on a tab (Mode, Act,
  Quest, Difficulty) goes to it, a click on a mode, act, quest or step chooses it, and a first
  click on a difficulty shows it and a second chooses it. The mouse wheel, or a click on the
  arrows beside the row, goes to the next or previous five difficulties (or the next quest).
- HUD: the skill bar shows the skills in the PC's order, 1 2 3 4 then the left and right mouse
  buttons (a small mouse with that button lit), with each key's name
  small on the slot's bottom edge (the console bar sits on the screen's edge, so there is no
  room under it), Q on the potion, and the same names on the Skills screen. With two or more
  local players the console's order comes back.

The mouse pictures are painted into the game's button pictures as they load, so they need the
mod on when the game starts; turned on later, the bar shows LMB and RMB as text until the next
start.

Not yet like the PC game: there is no drag and drop, the button pictures over people and objects
in the world are the controller's, and Hero Creation's gender and hero type need the keys (A and D,
Q and E) rather than a click. `src/mods/pc_controls.cpp`, `src/host/keys.cpp`
(`kPcKeys`), `src/mods/mouse.cpp`.
