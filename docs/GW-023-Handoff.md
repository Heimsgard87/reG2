# Gang Warfare • Alpha 0.2.3 development handoff

**RC1 review baseline** `4e05f05c7a10174462ff4cb48aea46f9124c2e08` on the garage cleanup line. Target branch for verification is `experiment/gw-023-rc1`. This is a candidate, pending live multiplayer and packaged-build checks.

## Evidence and scope

The git archive matches the post-change blob IDs for all 15 files in the supplied delta from `playtest-alpha-0.2.2`. The patch reversed and reapplied cleanly. The local and fork integration refs were both ten commits behind and zero ahead at the last fetch. Recheck before merging.

The developer reported a successful build and tests, both missions working, and a handoff with henchmen outside, car removed and door closed. Six standalone C++20 suites passed from the archive (core, encoder, bot, rounds, pacing and link warning). Those tests cover supporting systems. They do not run a two-client garage session. The supplied archive omits parts of the build tree and the GTA2 runtime data. No full package build or live network session was performed during this review.

## Where to look

| Area | Implementation and review notes |
| --- | --- |
| Pursuit | `47375a375`, `58a30d7cc`. Check `port/net/engine/gangwarfare/vehicles.cpp` for crew state. The former fleet-specific offset exception in `snapshot.cpp` was removed. The release delta leaves the base car physics files unchanged. |
| Recovery | `34cd119ce`, `f3189463d`. Check driver succession, return attempts and alternate-car patrols. `SweepFleetWrecks` checks occupancy, visibility, countdown, crusher and player history before retiring wrecks. A surviving passenger can still be busy fighting. |
| Contracts | `c2f200d3a`, `653964490`. Yellow phone selection in `port/net/session/client.cpp`, validation in `server.cpp`, ownership and payment in `gangwarfare/missions.cpp` under the engine directory. The arrow follows the marked car unless its owner is driving. The server checks slot, ped identity, faction, target, deadline and garage before paying. |
| Garage setup | `56c43bff3`, `7b59ef9d9`. `Source/Game.cpp` limits installation to Gang Warfare on wil-multi.gmp with downtown-6p.scr. South-facing thresholds at Z 2 are Loonies (40, 4), Yakuza (35, 188), Zaibatsu (192, 64). Each bay is four blocks wide and three deep. Failed floor or enclosure setup leaves the HQ road fallback available. |
| Handoff | `4ff6a6499`, `4e05f05c7`. Four corners inside and zero speed are required. Reserve clear exits and character capacity before moving passengers, then the driver. Lock and despawn the car. Successful garage deliveries bypass the ordinary retirement queue. A blocked handoff retries while parked, subject to the original deadline. |
| Network | Protocol 59 adds three door bits after the world lead fields. Check `internal.hpp`, `schema.cpp`, `world_entity.cpp` and the rollback tile mappings in `world.cpp`. Gameplay is mode-gated. The version and build check in `Server::Refusal` affects all multiplayer modes. |
| Diagnostics | Detailed fleet traces are opt-in with server environment variable `REG2_GW_FLEET=1`. Routine mission, briefing and initial arrow logs remain. TraceFleet still collects some state with logging disabled. No diagnostic code was changed in this docs patch. |

## Live checks before packaging

Run two clients built from the same commit. Use distinct names, a six-slot Downtown sandbox and no bots for the first pass. Keep the server and both client logs. Record the faction, slot, car ID, balances before and after, and which screen showed a problem.

| Test | Expected result |
| --- | --- |
| Each faction, driver and human passenger | Both clients see the same door state. Stop partly inside first, then park fully. No early payout. Both emerge safely, the car disappears on both screens and only the contract owner receives $15,000 once. |
| Wrong driver, lookalike, wrong garage | Start with doors closed. None opens the bay or earns payment. Return control to the owner and verify normal delivery. |
| Blocked exit and late join | Occupy the available pavement. Verify the car waits without splitting the crew. Back out, retry and clear space. Connect another client while a door is open and verify it sees the correct state. |
| Cancellation, loss and disconnect | Cancel while inside, destroy a target, let a job expire and disconnect the owner during separate attempts. Check no payout, cleared arrow, safe exit and no inherited job on reconnect or slot reuse. Check the two-minute faction cooldown after a job ends. |
| Round change and parallel jobs | End a timed round mid-job. Check old arrows, cooldowns and doors next round. Try two factions delivering at once. Test two owners of the same faction if both accepted before cooldown. |
| Interception | Killing the driver alone leaves the job active. Destroying the car pays $10,000 once. |
| Fleet recovery | Kill the driver of a viable patrol, leave and return. Watch for takeover or combat, then test a burning car. Occupied cars should remain safe. Check empty wreck removal off screen. |
| Standard multiplayer | Start without the Gang Warfare flag. Check ordinary doors, driving and HUD. Verify a 0.2.2 client is rejected and matching 0.2.3 clients can join. |

## Release sequence

1. Review and commit the documentation on RC1. Rebuild from a clean working tree and run the full configured test suite. Complete the live checks above.
2. Fetch the fork again. Check for divergent commits and run `git diff --check playtest-alpha-0.2.2..HEAD`. Fast-forward the integration branch only after approval and passing checks.
3. Build Windows x64 and Linux x86_64 clients and dedicated servers from the same final revision. Use the existing GangWarfare naming helpers with 0.2.3. Verify the build identifiers and smoke-test the packaged launchers with fresh directories.
4. Generate BUILD.txt and SHA256SUMS against final asset names. After publication is authorized, publish as `playtest-alpha-0.2.3`, download all six assets and verify them. Preserve the 0.2.2 tag and assets.

Track separately if reproduced: occasional unresponsive rival crew after disengagement and the report of unusually resilient Zaibatsu bots. Neither has a confirmed diagnosis in this review.
