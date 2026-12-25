# Gang Warfare development handoff

**24 December 2026 · Downtown playtest candidate**

Development continues on [experiment/gang-warfare](https://github.com/Heimsgard87/reG2/tree/experiment/gang-warfare).
The maintainer merged the native driving work locally and reported all eight
network tests passing after cleanup. Record the exact build with
`git rev-parse HEAD` when testing. The checkpoints below precede cleanup.

| Checkpoint | What changed |
| --- | --- |
| `c0cb41657` | Contracts, recruitment and squad AI before the driving work |
| `c678f4848` | Distant destinations, native navigation and scripted driver recovery |
| `6a8c966b0` | Aggression, speed thresholds and road recovery, with temporary diagnostics |

## The Oath

Reuse native game mechanics. Keep decisions on the server, isolate engine
changes to the intended vehicles and test one behaviour at a time. Preserve
ordinary traffic, police and single-player behaviour. Keep the driving tuning
stable through the first multiplayer playtest.

## Player controls and playtest coverage

Use the faction menu on join, the service phone to hire henchmen and
dispatch vehicles, and the mission phone to start jobs. Verify that all
clients show the top-of-screen scoreboard update after a rival kill.
Keep developer slash commands out of player instructions. Run the first
playtest through the menus so a broken interaction cannot go unnoticed.

## Where to look

Paths in the first four rows are relative to `port/net/engine/gangwarfare/`.

| Files | Responsibility |
| --- | --- |
| `missions.cpp`, `missions.hpp` | Contract state, target selection, escape destinations, cooldown, driver restoration and vehicle retirement |
| `mission_phones.cpp`, `mission_hud.cpp` | Mission phone locations and target navigation |
| `phones.cpp`, `recruitment.cpp`, `vehicles.cpp` | Service phones, followers, patrols and reinforcements |
| `factions.cpp`, `generators.cpp` | Affiliation, ownership and power infrastructure |
| `Source/CarAI.cpp`, `Source/car_ai_flags.hpp` | Speed control, traffic decisions, road recovery and AI flags |
| `Source/Car.cpp` | Vehicle physics model selection |
| `port/net/session/server.cpp`, `client.cpp` | Commands, scoring, phone interaction, briefings and mission targets |
| `port/net/core/protocol.hpp`, `port/net/engine/overlay.cpp` | Network message IDs and HUD display |

## Follow an escape through the code

1. In `UpdateContractDriver`, a target alerts within eight horizontal blocks
   and one vertical block. Save the original driving state, enable
   `bDriveAggressively` and set the car’s driver classification to
   `script_created_5`. This avoids the ordinary off-road abandonment timeout.
2. `AssignEscapeDestination` picks a distant road and uses
   `goto_area_in_car_14`. Leave a running objective alone. When it ends,
   retry destination assignment at most once per second.
3. In `ScanAheadForObstacles`, the restricted speed path uses the thresholds
   below. Unrestricted travel still uses the engine’s desired speed.
4. In `FollowRoadDirection`, when the car finds a road while seeking one,
   clear `mManeuverActive` for the evading contract car. This lets the next
   eligible road-arrow check choose a new direction. Collision handling can
   also end road seeking through a separate path.
5. Losing the pursuer beyond 30 horizontal blocks restores ordinary driving.
   Check `RestoreContractDriver` and `FinishContract` separately when testing
   loss of pursuit, cancellation, destruction and timeout.

| Restricted driving condition | Target | Brake | Handbrake |
| --- | ---: | ---: | ---: |
| Turning, inside junction, changing lane, active manoeuvre or seeking road | 0.10 | 0.13 | 0.16 |
| Other restricted navigation | 0.13 | 0.16 | 0.19 |

A planned turn alone no longer selects the lower thresholds. In one run
the planned flag appeared in 73 of 75 samples. Keep the native maximum
speed clamp. Both engine changes use `GTA2_NET_PLAY` and `IsEvadingContractCar`.

## Regression checks

Run from the repository root with the Linux build already configured.

```bash
git status --short --branch
git log -5 --oneline --decorate
git diff --check &&
cmake --build build_linux64 --parallel 6 &&
ctest --test-dir build_linux64 -L net --output-on-failure
```

Use the [README setup](../README.md#start-a-downtown-playtest) for clients.
For an open-ended server run the following command.

```bash
./build_linux64/reg2 --server --data "$HOME/.local/share/reG2" \
  --map downtown-6p --players 6 --gang-warfare --rounds off \
  --timelimit 0 --fraglimit 0 --port 27920
```

- **Solo launch** — Verify the first client enters play without waiting.
  Leave out `--police` for a police-free run. For a separate timed solo test,
  use the README match command with `--minplayers 1`.
- **Driving** — Try several models, traffic queues, tight turns and a shove
  onto the pavement. Check that a car can resume its route and that ordinary
  traffic still behaves normally. Test with police enabled separately.
- **Contracts** — Test all three mission phones, briefings, target arrows,
  destruction, $10,000 payout, 180-second expiry and 120-second faction
  cooldown. Check cancellation, simultaneous factions and target recycling.
- **Three clients** — Run one player per faction. Verify rival kills, squad
  credit, friendly fire, power loss and restoration, service purchases,
  passenger exit and death, reconnects, round victory and score reset.
- **Logs** — Keep lifecycle messages. The cleanup removes `nextDriveReportUs`
  and the periodic speed, traffic, recovery and native reports. Compare
  `git show 6a8c966b0:port/net/engine/gangwarfare/missions.cpp` if detailed
  instrumentation is needed again.

Before the recovery change, model 41 spent 68 consecutive samples below
0.040. On a later route the same model’s longest such stretch was three
samples. Model 57 recovered after six stationary samples and continued the
chase. These were separate playtests with different conditions. Record
position over time if stalls recur. Small movements reset the stopped timer
and its eight-bit counter can wrap.

## After the playtest

Investigate fair traffic allocation separately. Measure available traffic
around clustered and isolated players. Try slowing new spawns as a district
fills. Preserve visible vehicles when a player dies or leaves. Keep the
existing vehicle pool size for the first experiment.
