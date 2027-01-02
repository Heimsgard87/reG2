# Gang Warfare • Alpha 0.2.4 development handoff

## Candidate

The gameplay checkpoint is `21427e4e8` on `experiment/gw-024-rc1`. The supplied Git summary shows 11 commits across 27 files since `playtest-alpha-0.2.3`, with 1,265 insertions and 48 deletions. Keep the release tag on the final tested integration commit, including documentation. Do not reuse the gameplay hash as the package ID after committing these docs.

## Change map

| Commits | Area | Behaviour to preserve |
| --- | --- | --- |
| `0ab4fdff9`, `12698f4d8` | Formation and vehicle exits | Followers collect behind a stationary leader, turn with them and keep their identity through exits. |
| `662ec4cbe`, `92a554e27`, `10f858319` | Hunter crews and combat | Stagger recruitment across lives. Test boarding, population over time, mission driving and dismounts. |
| `857a7dee0` | Separation | Release distant on-foot followers after sustained separation. Protect door transitions. Clear ownership on disconnect and faction change. |
| `a5a2bacc0`, `0fdf5e72f` | HUD and bot roster | Rival arrows use separate entry and exit ranges. Names follow arena slots. Keep human faction choice intact. |
| `ae3626e59` | Hunter recovery | Avoid repeated vehicle swaps while allowing escape from genuinely stuck vehicles. |
| `84852784e` | Tank and patrols | Paid deployment, mounted combat, faction emblems and optional independent backup. Keep the steering adjustment confined to patrol. |
| `21427e4e8` | Molotov animation | A successful projectile spawn starts the pose. Leave the native attack, cooldown and backup pistol logic intact. |

## RC1 review

The uploaded Git archive identifies commit `21427e4e87fe35a04a8545ed6277c8c21588ffb7`. The comparison against the available 0.2.3 source matches the reported 27 files and totals. Protocol 59 is unchanged. The server also checks the build identifier, so distribute matching client and server builds.

The eight standalone test suites passed from the archive, including loopback transport and the script compiler. All 21 changed C++ units passed a permissive syntax check with supplemental port headers. These checks do not cover a full linked game or live gameplay. The follow-up patch explicitly gates the tank decal position and throttle adjustment on active Gang Warfare in Source/Car.cpp. Test the resulting build before integration.

The temporary tank trace is gone. Timing, street, follower and corpse traces are opt-in. Hunter spawns and dispatches can still produce ordinary event logs. Keep REG2_GW_DEV_COMMANDS unset on shared servers. Enabling it grants test commands to connected players.

## Verification before integration

- [ ] Clean-build and run the eight net tests locally. Repeat after integration.
- [ ] Check a standard game without Gang Warfare, then verify the faction tank emblem and speed in Downtown. Try a second tank while one is active. Confirm no fee for refusal. A credited rival tank explosion should pay $15,000 and one point.
- [ ] Run a 20–30 minute Downtown match with two human clients and six Hunter slots. Confirm joining, reconnecting and switching factions preserve distinct names and balance where bots are available. Seven players can split 3/2/2.
- [ ] Approach a rival from beyond 28 blocks, cross 24, return to 26 and move beyond 28. Confirm friendly and contract arrows stay visible as usual.
- [ ] Test a full car and a spare seat. Return quickly for a follower, then leave one behind for over 10 seconds at more than 16 blocks along one axis. Check that hiring capacity returns. Watch Hunter pickup and dismount behaviour under fire.
- [ ] Observe Molotov throws from both clients, including a close-range pistol switch. Check human grenades and Molotovs separately.
- [ ] With developer commands unset, verify /gangtank is denied. Try the wrong phone, insufficient funds and an offline phone. A failed dispatch must cost nothing. A successful dispatch must debit $35,000 once. Verify zero to two backup cars, mounted fire, turret display on both clients, ordinary patrols and pursuit after a target appears.
- [ ] Complete Interception and Vehicle Retrieval. Verify garage doors, passengers, payment to the contract holder only, failure and retry. Check street gang populations late in the match.
- [ ] Watch for the earlier CarAI crash, the client presentation pause near frame 18,179 and delayed corpse changes. Slight corpse shifts and occasional tank navigation trouble are known. A repeat crash or major regression warrants investigation before release.

## Release

Fetch the fork and confirm integration has no unique commits before a fast-forward. Record the final full commit ID. Use the existing GW-Package and GW-Publish helpers for 0.2.4. Verify both Windows ZIPs, Linux AppImage and Linux server archive against BUILD.txt and SHA256SUMS. Smoke-test a packaged client and server before publishing. Verify all six downloads afterwards. Keep 0.2.3 intact.

Start subsequent changes on a new experimental branch. Future work includes rotating independent job phones, more contracts and investigating patrols that stay focused on a lost target.
