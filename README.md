<p align="center">
  <img src="gang-warfare.png" width="500" alt="Gang Warfare — powered by reG2">
</p>

# reG2 — Gang Warfare

## Playtest Alpha 0.2.4 — Downtown

**Bring your crew, watch for rival Hunters and save $35,000 for a faction tank.**

Use the matching Gang Warfare **0.2.4** client and server packages from
[the fork's releases](https://github.com/Heimsgard87/reG2/releases).
The upstream downloads farther down this page are for standard reG2.
Each player and host needs their own GTA2 data.
Update clients and servers together. Alpha 0.2.4 uses protocol **59** and
requires matching builds, including in regular multiplayer.

### What's new

- **Faction tanks** stay crewed in combat and use their cannon against rivals. Up to two patrol cars can join the dispatch.
- **Named Hunters** can bring a shotgun guard and an SMG guard. They can wait up to three seconds for passengers and dismount near opponents on foot.
- **Henchmen** form up behind you when you stop. Vehicle exits are smoother and Molotov throws follow the actual bottle launch.
- **Rival player arrows** appear within 24 map blocks and stay visible until the rival moves beyond 28. Friendly arrows and contract markers keep their usual range.

### Hosting a match with bots

Downtown Gang Warfare enables up to two roaming patrols per gang by default.
To disable them, set `REG2_GW_AMBIENT=0` on the server before launch.
Players can still dispatch vehicles from the blue phone.

Use the following server arguments to populate all six slots:

    --map downtown-6p --players 6 --gang-warfare --arena hunter,rammer,hunter,rammer,hunter,rammer --rounds on --timelimit 30 --fraglimit 50 --port 27920

For an open-ended sandbox session, replace `--rounds on --timelimit 30 --fraglimit 50`
with `--rounds off --timelimit 0 --fraglimit 0`.

To play against Hunters only, use `--arena hunter,hunter,hunter,hunter,hunter,hunter`.
Set `REG2_GW_BOT_NAMES` on the server to override names in slot order.
For example, `Ace,,Sparks` keeps the default name in the second slot.

### Automatic team balancing

Choose freely. Bots will balance the gangs.

When a human joins a full server, an arena bot temporarily steps
aside. Once a faction is selected, the server automatically
redistributes available arena bots to balance faction populations.

Human players are never forced to change factions. Independent
players are excluded from team balancing. Bots return after the
player's reconnect reservation expires.

### Playtest limitations

- Downtown only.
- A tank may take several attempts to clear a tight bend.
- A body may shift slightly around respawn.
- Hunter and Rammer are the recommended faction-aware bot types.
- Soldier targeting has not yet been adapted for Gang Warfare.
- Friendly fire remains possible.
- Perfect team balance depends on available arena bots.

Join the Zaibatsu, Yakuza or Loonies in Downtown. Recruit a crew, protect your
gang’s generators and hunt down getaway cars while rival players hunt you.
Gang Warfare is an experimental multiplayer mode built on reG2.

Press `/` or `F10` to open multiplayer chat. Type your message and press Enter.
For a command, type the leading slash once chat is open.

## Choose your gang

Pick **Zaibatsu**, **Yakuza** or **Loonies** from the faction menu when you
join. The scoreboard at the top of the screen shows all three gangs’ scores.
Take down rival players to earn points for your gang.

## Build your crew

At your gang's base, approach a display on foot to see the price.
Walk onto it to buy. Step away and return to make another purchase.

| Weapon | Ammo | Price | Recruitment coin | Hire cost |
| --- | ---: | ---: | --- | ---: |
| Shotgun | 15 | $200 | Shotgun guard | $300 |
| Silenced Uzi | 20 | $300 | SMG guard | $500 |
| Grenades | 5 | $400 | Molotov guard | $700 |

You can hire up to four guards from coins. Use your horn near friendly
gang members to recruit from the street. You can lead up to seven followers
in total, including up to three street recruits.

If a follower misses your ride, come back quickly to regroup. A follower on
foot who stays more than 16 blocks away along either map axis for about
10 seconds can leave the squad. This frees a spot for a new recruit.

Visit your gang’s **blue service phone** on foot to dispatch a patrol car,
a reinforcement van or a **$35,000 tank**. The tank driver operates the cannon.
The server sends up to two additional patrol cars if capacity allows. They
patrol independently. A successful tank dispatch always costs $35,000,
even if no backup cars are available. A failed dispatch costs nothing.

Each gang can field one active tank. Destroy a rival gang’s tank in combat
for a $15,000 bounty and one gang point. The game must credit you with the
explosion. Sinking or crushing the tank does not count.

Keep an eye on the power indicators in the HUD. Your gang has three
generators. If rivals destroy all three, the service phone goes offline until
power returns.

## Choosing a contract

Walk up to your gang’s **yellow mission phone**. Both jobs give you **three minutes**.
Follow the HUD arrow to the moving target. The driver may try to lose you.

| Job | Objective | Reward |
| --- | --- | ---: |
| Interception | Destroy the marked car. Killing the driver alone leaves the job active. | $10,000 |
| Vehicle Retrieval | Take the wheel of the marked car and bring it back intact. | $15,000 |

### Delivering a stolen car

1. Once you take the wheel, follow the arrow to your gang’s garage. If you get out, the arrow points back to the car.
2. Approach the doors from the street. The contract holder must drive the marked car. A lookalike or a teammate at the wheel won't open the garage.
3. Drive all the way in and stop. Keep everyone seated. If the sidewalk is blocked, stay parked while the server looks for room.
4. You and your passengers appear outside. The car disappears and you get paid. The doors close once the bay and doorway are clear.

If a garage is unavailable at setup, follow the arrow to the HQ road drop and stop there.
Use `/missionstatus` to check the job or `/missioncancel` to abandon it.

Your gang shares a **two-minute cooldown** starting when the job ends.
If the full three minutes expire, the earliest retry is five minutes after acceptance.

| Gang | Mission phone location (map blocks) |
| --- | --- |
| Zaibatsu | (234.50, 63.50, 3) |
| Yakuza | (76.49, 163.57, 2) |
| Loonies | (54.71, 15.26, 2) |

## Start a Downtown playtest

Using a packaged server? Start with the [server quick start](port/packaging/server/README.md).
Building from source? See the [build instructions](#building)
below. These Linux examples assume the executable is in `build_linux64`.

Choose **one** server command below. Leave the server running and open a
second terminal for the client, even when playing solo.

### Play solo or run an open-ended sandbox

Start here if you want to explore Downtown or take contracts on your own.
Friends can still join later. The six slots set capacity. `--rounds off`
skips the wait for a second player, and the two zero limits keep the session
running without a match timer or faction score cutoff.

```bash
./build_linux64/reg2 --server --data "$HOME/.local/share/reG2" \
  --map downtown-6p --players 6 --gang-warfare --rounds off \
  --timelimit 0 --fraglimit 0 --port 27920
```

### Host a six-player match

The default match waits for two players. Add `--minplayers 1` to start
a timed match alone. Gang Warfare uses the default frag mode
(`--gametype 1`). The first gang to 50 frags ends the round early.
Otherwise the round ends after 30 minutes.

```bash
./build_linux64/reg2 --server --data "$HOME/.local/share/reG2" \
  --map downtown-6p --players 6 --gang-warfare \
  --timelimit 30 --fraglimit 50 --port 27920
```

### Connect from the same computer

```bash
./build_linux64/reg2 --data "$HOME/.local/share/reG2" \
  --connect 127.0.0.1:27920 --name PlayerOne
```

Other players should replace `127.0.0.1` with the server address and choose
their own names.

### Recommended Match Settings

| Playstyle | Time Limit | Frag Limit |
| --- | ---: | ---: |
| Quick | 15 minutes | 25 |
| Standard | 30 minutes | 50 |
| Extended | 60 minutes | 100 |

Longer matches encourage players to develop their faction,
invest in reinforcements and engage with rival infrastructure.

Omit `--police` to keep police disabled. Add `--police` to enable them,
or `--police 1` through `--police 6` to specify the maximum
wanted level. The server treats `--police 0` as one star.

## Development

Getaway drivers use native road navigation, vehicle handling and recovery.
Heavy traffic and tight corners can still delay them. When reporting a stuck
driver, include the build, location, vehicle and what happened before the stop.

See the [Alpha 0.2.4 handoff](docs/GW-024-Handoff.md) for the multiplayer checks
and the [project handoff](docs/gang-warfare.md) for earlier implementation notes. Thanks to the reG2 developers and contributors.
The original project documentation follows.

---

# reG2

**reG2 is the definitive edition of GTA2 (Grand Theft Auto 2)**: the original 1999 game, rebuilt from its
decompiled source, running natively on Windows, Linux, macOS, Android, the Nintendo 3DS and
[in your browser](https://reg2-project.github.io/reG2/).

It plays like the original: the game logic is the same code, at its original 30 steps per second. Around
it, reG2 polishes everything you touch: smooth frames at your screen's refresh rate, widescreen up to 32:9, a real options menu,
full gamepad support, saves that don't punish you, modern online multiplayer, and extras like new lighting, day and night, twin stick
controls and more, each one optional and tuned to feel like it was always part of the game.

> [!WARNING]
> **reG2 is a beta.** Expect bugs, and please report them. Multiplayer is new and still rough around the edges.

You need your own copy of GTA2 for PC. The free 2004 release works.

**[▶ Watch the trailer (4K 60 fps)](https://youtu.be/Zov_DqJP3VU)**

[![Downtown at night](docs/images/pc_night_street.png)](https://youtu.be/Zov_DqJP3VU)

## Why reG2

reG2 approaches GTA2 the way a game designer would remaster it: keep what makes it fun, smooth out what
has aged, and make every addition fit. It respects DMA Design's original work and art style: new lighting,
effects and menus follow the game's own graphics, colours and rules, so they blend in. Each change, from the lighting to the saves, is played, compared
with the original and fine-tuned until it feels like it was always there. What changes how GTA2 plays
stays optional, so you choose your own balance between 1999 and today.

- **Faithful first.** CLASSIC is the 1999 game, exactly as it played.
- **Modern comfort.** Autosave, job retry and frenzy respawn spare you long replays.
- **Menus.** Every menu works with mouse, keyboard, gamepad or touch.
- **Sturdier than the original.** Crashes of the original are fixed, including some the community found.
- **Modern multiplayer.** A new netcode replaces the original's outdated DirectPlay game: players just join,
  with no ports to open, and the game stays responsive even with lag.

## Download

| System | Download |
|---|---|
| <img src="docs/images/icons/windows.svg" width="18" height="18" alt=""> Windows 10 or later | [reG2-windows-x64.zip](https://github.com/reG2-project/reG2/releases/latest/download/reG2-windows-x64.zip) |
| <img src="https://cdn.simpleicons.org/linux/8b949e" width="18" height="18" alt=""> Linux | [reG2-linux-x86_64.AppImage](https://github.com/reG2-project/reG2/releases/latest/download/reG2-linux-x86_64.AppImage), or [Flatpak](https://github.com/reG2-project/reG2/releases/latest/download/reG2-linux-x86_64.flatpak), or [tar.gz](https://github.com/reG2-project/reG2/releases/latest/download/reG2-linux-x86_64.tar.gz) |
| <img src="https://cdn.simpleicons.org/apple/8b949e" width="18" height="18" alt=""> macOS 11 or later (Apple Silicon and Intel) | [reG2-macos-universal.zip](https://github.com/reG2-project/reG2/releases/latest/download/reG2-macos-universal.zip) |
| <img src="https://cdn.simpleicons.org/android/8b949e" width="18" height="18" alt=""> Android 8.0 or later (ARM, 32 or 64-bit) | [reG2-android-universal.apk](https://github.com/reG2-project/reG2/releases/latest/download/reG2-android-universal.apk), or <a href="https://apps.obtainium.imranr.dev/redirect?r=obtainium://app/%7B%22id%22%3A%22io.github.reG2_project.reG2%22%2C%22url%22%3A%22https%3A%2F%2Fgithub.com%2FreG2-project%2FreG2%22%2C%22author%22%3A%22reG2-project%22%2C%22name%22%3A%22reG2%22%7D"><img src="docs/images/icons/obtainium_badge.png" height="40" alt="Get it on Obtainium" align="middle"></a> |
| Web browser | [Play in your browser](https://reg2-project.github.io/reG2/play/) with your own GTA2 folder |
| <img src="docs/images/icons/3ds.svg" width="18" height="18" alt=""> Nintendo 3DS (homebrew) | [reG2 3DS](https://github.com/reG2-project/reG2-3DS), its own repository |

All releases are on the [releases page](https://github.com/reG2-project/reG2/releases).

[![Get it on RecompLauncher](https://recomplauncher.com/assets/press/launcher/badge-dark.svg)](https://recomplauncher.com/game/reg2)

- **Windows:** unzip anywhere and run `reg2.exe`.
- **Linux:** the AppImage is the simplest: make it executable and run it. For the Flatpak,
  `flatpak install --user reG2-linux-x86_64.flatpak` (needs Flathub set up). The tarball runs with `./reg2`.
  Nothing else to install: reG2 brings its own libraries and only uses the graphics, display and sound
  libraries every Linux desktop already has.
- **macOS:** the app isn't signed by Apple, so the first time, right-click it and choose Open.
- **Android:** install the APK and allow installs from that source when asked, or use Obtainium, which also keeps
  it up to date.

On first start reG2 asks for the game files: it can copy an existing GTA2 install, or install from the
free Rockstar Classics installer or the CD. Saves and settings go in your user folder: see [Where files go](#where-files-go).

### Community ports

Other people have taken reG2 to more systems. These ports are unofficial: they live in their own repositories,
so report their bugs there.

| System | Port |
|---|---|
| <img src="docs/images/icons/xbox.svg" width="18" height="18" alt=""> Original Xbox (homebrew) | [reG2 for the original Xbox](https://github.com/MrMilenko/reG2) by MrMilenko |

## Classic or enhanced

On first start, CHOOSE YOUR STYLE asks how you want to play. CLASSIC is the game as it was in 1999:
same lighting, same controls, saves at churches only. ENHANCED turns on refined lights and shadows, the
day and night cycle, twin stick controls, autosave, job retry and frenzy respawn. Nothing is forced: every extra below
can be turned on or off later in OPTIONS (start menu, or Escape in game), one by one.

![CHOOSE YOUR STYLE](docs/images/pc_welcome.png)

Whatever you pick, reG2 runs at your screen's resolution and refresh rate (a wide screen shows a bit more
on the sides), while the game keeps its original speed. The settings are in the game: OPTIONS replaces GTA2
Manager, the original's separate settings program, and Escape pauses a game and opens the same menu.

![The options menu](docs/images/pc_options_menu.png)

## Extras

**Graphics.** GRAPHICS > PRESET switches between CLASSIC and ENHANCED: true colour, per-pixel lighting,
car headlights, light from gunfire, explosions and fires, fire effects (heat haze, smoke and embers),
ambient occlusion, soft shadows, bloom, anti-aliasing.

![Classic and enhanced graphics](docs/images/pc_compare_graphics.png)

**Day and night.** GAME > LIGHTING > DAY-NIGHT CYCLE instead of the fixed dusk.

![A full day in 20 seconds](docs/images/pc_day_night.gif)

**Frame rate.** 60 fps by default, up to 240 or as fast as your screen (DISPLAY > FRAME LIMIT, where
30 ORIGINAL brings back the original's rate). The game still runs at its 30 steps per second and the
frames in between are interpolated, so it plays exactly the same, just smoother.

**Controls.** CONTROLS lets you change every key, in three columns: the original keys, a second set and
the gamepad.

- **Keyboard and mouse:** the second set is ready to use: WASD to move, F to get in and out of cars,
  left click to shoot, the wheel to change weapon.
- **Gamepad:** complete, beyond the original's basic joystick: any pad plugged in, analog driving, every
  menu, its own button pictures.
- **Twin stick** (CONTROLS > TWIN STICK), in the style of Hotline Miami: move with one stick or WASD, aim
  with the other or the mouse. Shots go where you aim and the camera leads a little ahead the way you aim;
  hold Shift (LT on a pad) to look out toward the cursor. The turrets of the fire truck, tank and gun jeep aim the same way.
- **Touch** (Android): a stick and buttons on foot, a steering bar with GAS and BRAKE in vehicles, two sticks with
  twin stick. They hide while a gamepad or keyboard is used.

![Twin stick](docs/images/pc_twin_stick.gif)

![Twin stick by touch on Android](docs/images/android_twin_stick.jpg)

**Minimap.** DISPLAY > MINIMAP (off by default) adds a small map of the streets around you in the bottom left
corner, with the gangs' icons, the job's targets, the places you have found, the gangs and peds out to get you and the
police around. It zooms out as the camera rises with speed. MINIMAP STYLE picks its frame: a police scanner drawn in
the HUD's style, or a round radar as in GTA3. The map is drawn in the level's colours, on an old monitor with a radar pulse in the scanner.

<p>
  <img src="docs/images/pc_minimap_scanner.png" width="49%" alt="The minimap as a police scanner">
  <img src="docs/images/pc_minimap_radar.png" width="49%" alt="The minimap as a round radar">
</p>

**City map.** MAP in the pause menu, or M in a game, shows the whole city with its districts and the gangs'
territories, and the church where you save. Garages, phones and other places appear on it once you have been near
them, and the streets you have yet to visit stay dark. Zoom in, look around and set a waypoint: an arrow then leads you there.

![The map of Residential, partly explored](docs/images/pc_city_map.png)

**More languages.** On top of GTA2's English, French, German, Italian, Spanish and Japanese, reG2 is translated
into Polish, Portuguese (Brazil and Portugal), Dutch, Russian, Ukrainian and Turkish.

**And also** 3D sound, camera zoom, HUD scale, a frame rate counter. The new menus follow the game's language, as far as your
copy of the game has it.

## Multiplayer

The original's network game was peer to peer over DirectPlay, which today's Windows barely supports: every player
had to open ports, and the whole game slowed down as soon as one player's connection did. reG2 replaces it with its
own netcode, built the modern way: a server runs the game, players join it from the menu, and it plays well even with
a high ping. Up to 10 players, with bots to fill in.

![Ten players on Residential](docs/images/pc_multiplayer.png)

Choose MULTIPLAYER in the start menu to join a server. To host one, see the
[dedicated server's guide](port/packaging/server/README.md).

## Saves

reG2 keeps the original church saves, one per city, and adds an optional autosave, job retry and frenzy respawn.

**Churches.** Church saves work exactly as before: same cost, and the same file the original reads. reG2
also keeps one per city, so you can go back to a city you left.

**Autosave.** GAME > AUTOSAVE saves after each job or kill frenzy and as you leave a city. A small SAVING
sign shows while it writes. When you quit from the pause menu, you choose: SAVE AND QUIT, or QUIT
without saving.

![The SAVING sign](docs/images/pc_saving.gif)

**Retry jobs.** GAME > RETRY JOBS: when a job or a kill frenzy fails, retry it from the pause menu, a few
steps from where it started, with the money you had then.

![RETRY in the pause menu](docs/images/pc_retry.png)

**Frenzy respawn.** GAME > FRENZY RESPAWN: a failed kill frenzy comes back on the map, like a job's phone after a
failure: its skull at once, or for a vehicle frenzy a new vehicle where the first one was parked, as soon as that spot
is clear and out of sight. A passed frenzy never comes back.

**Load game.** RESUME SAVED STATUS shows your saves with a tab per city: church save, autosave and retry,
each with its money, jobs passed and date.

![LOAD GAME](docs/images/pc_load_game.png)

AUTOSAVE, RETRY JOBS and FRENZY RESPAWN are off unless you turn them on, or pick ENHANCED. Purists can ignore all of it:
with CLASSIC, only churches save, as in the original.

## Where files go

reG2 looks for the game in `GTA2_DIR`, the current folder and its own folder, else in the per-user folder
below, where the first start copies it. Settings (`gta2_registry.ini`) and saves (`player/`) sit next to
the game data; `reG2.log` is written only after a crash or an error. Started from RecompLauncher, all of it
goes in the game's `recompdata` folder instead.

| System | Per-user folder |
|---|---|
| Windows | `%APPDATA%\reG2\` |
| Linux (AppImage, tar.gz) | `~/.local/share/reG2/` |
| Linux (Flatpak) | `~/.var/app/io.github.reG2_project.reG2/data/reG2/` |
| macOS | `~/Library/Application Support/reG2/` |
| Android | `Android/data/io.github.reG2_project.reG2/files/game/` (removed with the app) |

## Building

See [`port/README.md`](port/README.md). The matching build from gta2_re (MSVC 6, `build.py`) still works
as before.

## Credits

- reG2 is built on [gta2_re](https://github.com/CriminalRETeam/gta2_re) by the CriminalRETeam, and the
  credit for the game code goes to them: they rebuilt GTA2 (PC, version 10.5) function by function, in C++
  that compiles back to the original machine code.
- reG2's own code (port/) is written with AI coding tools (Claude), directed, played and checked by hand.
- [SDL3](https://libsdl.org), [OpenAL Soft](https://openal-soft.org).
- Some of the crash fixes come from the community, among them [Vike's GTA2 11.44](https://gtamp.com/gta2/) patch.
- The logo uses the [Michroma](https://github.com/googlefonts/Michroma-font) font (OFL).

## License

The port's own code (`port/`) and the workflows (`.github/`) are under the
[GNU AGPL 3.0 or later](port/LICENSE): if you share or host a modified version, share its source too, and
keep the "Based on reG2" attribution ([`port/NOTICE`](port/NOTICE)). The game code in `Source/` comes from
gta2_re, which has no license, and is not ours to license.

Grand Theft Auto and GTA2 are trademarks of Take-Two Interactive. Not affiliated with Rockstar Games or
Take-Two. No game data included.
