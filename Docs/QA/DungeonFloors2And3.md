# Dungeon floors 2 and 3 gameplay QA

Tested on December 8, 2026 on Kaladin with Unreal Engine 5.5. The campaign tests use the persistent dungeon master and its placed transition levers. The streamed packages are `Lvl_DungeonFloor_2` and `Lvl_DungonFloor_3`. The last name is the spelling used by the game and the Keep shipping profile.

## Fix verification

The issues listed below were reproduced before the fixes. This table records the follow-up tests against the changed project. Local evidence paths are relative to `Saved/Level23QA`.

| Change | Verification | Evidence |
| --- | --- | --- |
| Floor 3 late join | Four starts stream with floor 3 at the arrival landing. Each had flat supporting collision. After a normal descent with all pumps drained, the new guest stood at (−7350, 1330, −3560.3) at 0, 3, 8 and 14 seconds without movement input. The host remained grounded. | `Fixes/Grounded-20261208-041604-117/Verified.json` and `Host-landing.json` |
| Floor 2 late join | A guest who joined after the top lever was switched off saw the same level 2, the same two active levers, and the same surface and rescue height as the host. These values held through the full 14-second check. | `LateJoin/Late-20261208-042141-797/Verified.json` |
| Floor 2 water and controls | All 123 co-op checks passed. Returning from floor 3 restored the fully drained surface at Z −3760.1 cm. Going from floor 2 to 1 and back restored the partly drained surface at −1197 cm. Both players stayed grounded at their arrival gates. The visible handles, collision heights, lever flags, and boiler audio marker matched the authoritative values. Deliberate submersion still triggered rescue. | `WaterFix/WaterNetwork-20261208-042524-445/WaterResults.json` |
| Key consumption | Using the only key opened the floor 3 door and removed the key. Repeating the interaction preserved inventory. The floor 2 trapdoor refused the spent key and accepted a newly collected one. A two-key run spent exactly one per door. Playing a key card and dying with a key each produced a single world pickup and cleared ownership. | `KeyFix/Summary.json` |
| Floor 3 guard routes | Two water collision volumes were left in the navigation system after floor 2 unloaded. They now affect player collision without contributing navigation obstacles. All 29 patrol routes passed on both floors, up from 17 on floor 3. All four floor 3 guard starts projected onto navigable ground. The previously idle eastern guard walked 29.91 meters autonomously. | `NavFix/Verify-20261208-042708-285/Patrol.json` |
| Open key door | A guest arriving after the door opened received its open state. Closing and reopening synchronized the panel and player collision on both machines. Held forward movement through the opening now measures a maximum step of 15 cm. | `Fixes/DoorWalk-20261208-042523-962/Verified.json` |

The initial follow-up solo replay descended through both floors, collected the floor 3 artifact, returned through floor 2, and extracted on floor 1. One paused results screen opened. The game then returned to the lobby with a living, unpaused player and no results screen. See `Fixes/Lobby-20261208-042944-489/Objectives.json`.

The Editor module and Win64 Shipping executable compiled and linked without compiler warnings. Both changed C++ implementation files also compiled separately with unity builds disabled. See `Fixes/ShippingWaterFinal.log` and `Fixes/ShippingLink.log`. Shipping packaging was left to the next local cook.

## Follow-up on the remaining issues

### Player feedback and descent

- **Floor 2 pipes.** The server previously created the transition on its own viewport. The traveling character now sends the existing widget to its owning player. Each character keeps a separate movement timer and stun handle, so one traveler cannot overwrite another's pending teleport. The authored timings remain 1.3 seconds to teleport, 0.75 seconds more to release the stun, and another 0.75 seconds before removing the overlay.
- **Locked door.** The server still checks the key. A rejection now plays the existing keyhole animation on the interacting player's machine. The success path still spends the key and opens the door for everyone.
- **Forward descent.** The previous artifact applied a damage effect with no damage value to every living player. The effect did nothing to health and produced an error. The isolated effect branch was removed. The design assumption is that taking the elevator carries no health penalty. The separate revival and artifact logic remains in place.
- **Card draw timer.** When travel releases the particle component, the timer now skips the particle writes and continues updating the bar. The host and guest traveled from the tutorial hub to the dungeon, each received three cards and passed the 12.5% and 87.5% bar checks with and without the component. Neither log contained a script warning. This headless check does not establish particle appearance. See `CardTimerFix/Run-20261208-045154-125`.

### Measured results

| Check | Result | Local evidence |
| --- | --- | --- |
| Pipe and door ownership | Separate host, guest and simultaneous trips showed one overlay per traveler for 2.61–2.78 seconds. Each stun cleared and input returned. The lock reached −14.92° and +14.92° on the interacting machine only, then returned to 0°. The guest walked 9.95 m through the unlocked door. | `FeedbackTest/Run-20261208-045401-404/Results.json` |
| Damage on descent | All 10 checks passed. Healthy host and wounded guest stayed at 2.0 and 1.5 health, respectively. Their shields stayed at zero on both machines across both descents. No missing magnitude errors appeared. This run exposed an additional boiler callback reading unloaded water data. | `DamageFix/Run-20261208-045353-724/Results.json` |
| Keyhole, leaves and HUD | The two translucent meshes now use standard mesh rendering. Direct3D 12 captures showed cyan keyholes on both floors and green leaves on the artifact. The two material warnings fell from 226 occurrences to zero. Removing the rendering Blueprint's per-frame print cleared the numeric column over the health display. Brief unrelated development messages still appeared. The optional floor 3 camera failed to reposition, so the separate keyhole capture is the useful close-up. | `VisualFix/Run-20261208-045214-237/` |
| Elevator input | A second use 0.5 seconds after the first previously reversed the switch during travel. A shared transition flag now blocks both levers only after a valid departure and clears on arrival. A rejected use left the switch available. Repeated outbound and return presses each yielded one floor change. | `StreamingFix/Guard-20261208-045649-480/Game.log` |

### Final regression checks

- **Navigation.** Floors 1 and 3 no longer carry duplicate Recast actors. A small persistent navigation volume at the elevator keeps the master mesh valid between floors. The fixed pool of 2,048 tiles uses the same tile index width as the serialized map. A second interaction after 0.5 seconds was ignored on both descents. All 29 patrol legs on each floor had complete routes and all seven guard starts projected onto the mesh. No navigation or script warnings appeared in `StreamingFix/Combined-20261208-050056-948/Game.log`.
- **Solo campaign.** The player drained all three pumps, collected the floor 3 artifact, returned through floor 2 and extracted on floor 1. The run paused with one results screen. The lobby loaded with a living player, no pause and no results screen. See `Fixes/Lobby-20261208-050050-669/Objectives.json`.
- **Build.** The Editor module and Win64 Shipping target compiled and linked with no compiler warnings. A separate non-unity build exposed a missing include for UWorld in the event manager. After adding it, both character files compiled independently in Shipping. Routine event broadcasts now log at verbose level. See `../RunEndQA/Editor-FeedbackOwnership.log`, `FeedbackFix/ShippingFinal.log` and `FeedbackFix/Standalone.log`. These checks did not cook or package the changed assets.
- **Final multiplayer replay.** All 25 checks passed with 80 ms simulated lag. Both processes exited with code 0. A replicated stun now stops running locally without sending a sprint request from a machine that does not own the pawn. The boiler callback checks that the water actor is still valid before reading its level during unload. The replay went from floor 1 to 2 to 3 and back to 2. Both logs had zero script warnings, navigation warnings, ownership errors, invalid water references, ensures or fatal errors. See `FeedbackTest/Run-20261208-050215-236/Results.json` and both logs there.

### Remaining observations

The soundness of the code build and the cleanliness of runtime logs are separate checks. The local guest still logged three startup artifact child-actor renames and two Advanced Sessions warnings while looking up a player name before the controller and state were available. Streaming occasionally took several hundred milliseconds. The solo editor game also logged a reinstanced tutorial hub actor being destroyed without a world context. Other startup messages concerned Unreal plugins, certificates and disabled Steam. No failure in the tested route was attributed to those messages. The boiler check verified reference safety and did not assess the sound by ear.

### Repeatable co-op checks

1. Enter floor 2 with a listen host and guest. Use the same pipe as guest alone, host alone, then both together. On each use, check the overlay, exit position, movement and stun state separately on both computers. Only travelers should see the fade. Each should arrive once and regain movement.
2. Drain all three pumps and descend. With empty hands, try the key door once from each seat. The lock should rock in both directions and settle, and the panel must stay closed. Collect one key as the guest. Open the door, walk through it and try the floor 2 trapdoor with the spent key.
3. On a fresh run, have one wounded and one healthy player descend without picking up either artifact. Compare health and shields before and after both descents. Check the log for missing damage magnitudes.
4. Try the elevator with one player outside, then gather both players and press it twice half a second apart. Check that exactly one floor loads. Take the artifact and verify the forward lock and the return route separately.

The original findings below describe the pre-fix build.

## Original issues

| Priority | What the player experiences | How to reproduce and verify a fix |
| --- | --- | --- |
| Critical if mid-run joining is allowed | A guest joining floor 3 drops into the void. | Drain all three floor 2 controls, descend normally, keep the host grounded, and connect a fresh guest. Floor 3 streamed correctly. The server found zero player starts and spawned the guest at world X=0, Y=0. Without any input they fell to Z −32,638 cm by eight seconds and was still falling at Z −56,505 cm after 14 seconds. The host stayed on solid ground. Either place incoming players at a safe, validated floor 3 checkpoint or explicitly handle mid-run joins according to the game rule. Verify reconnects as well. |
| High | A guest unlocking the floor 3 door gets stuck briefly, then snaps through. | Collect a key as a guest, unlock the door, and walk both players down the same line through it. Both saw the panel descend 500 cm. The host capsule passed through. The guest capsule hit the blocking volume and stopped 236 cm short of the endpoint. With held forward input at 80 ms simulated lag, the guest stalled for about half a second, then jumped 238 cm in one frame. The largest host step was 15 cm. The door ultimately allows passage. Replicate the collision state as well as the panel position. The locked-door wiggle also played only on the host when the guest had no key. |
| High | One key can open two different doors. | Collect one key as the guest. Open the floor 3 key door, observe the key card disappear, then return and open the still-locked floor 2 trapdoor without collecting another key. Both seats retained the run flag for owning a key. Verify that opening one door consumes the authoritative key once. |
| High | Some floor 3 guards cannot follow their patrol routes. | After draining the water, entering grounded and allowing navigation to rebuild, 12 of 29 authored patrol segments had no complete route. Three of four guards had affected routes. All nine off-mesh waypoint entries had solid ground below and were inside the navigation bounds. One guard stayed idle near (−9730, −1100, −3044). Rebuild or adjust coverage at the affected walkways and repeat the route checks. |
| High | Returning from floor 3 refills floor 2 and displaces the party. | Drain floor 2 with all three levers, descend with two players, and use the same gate to come back. Water returned from about Z −3760 cm to −142.5 cm. Both players were caught at the gate and sent to the pipe respawn. Preserve the run’s water and lever state across unloading. Verify both seats remain grounded at the return gate. |
| Medium | The host sees the pipe transition when a guest uses a floor 2 pipe. The guest teleports without that visual cue. | Have only the guest use a pipe. The correct pawn reached its exit while the host stayed put. Independent viewport checks found the transition widget on the host and never on the guest during the eight-second observation. Send the transition to the interacting player’s controller and retest with each seat. |
| Medium | Forward descent logs a damage-effect error for every living party member. Injured players received no health change. | Leave the floor 1 and floor 2 artifacts behind and descend with two living players. Each forward trip produced two missing `Data.Damage` errors. The prior floor’s artifact pickup handles the lever flip in `ResolvePointOfNoReturn` and applies `GE_DamageHealth` without supplying its magnitude. Health stayed at 1.25 for the host and 1.50 for the guest, with zero shield throughout. Confirm the intended rule before changing the amount. |
| Low | Two dungeon meshes use materials their Nanite render path cannot draw as authored. | A D3D12 game session repeatedly reported `M_PawMovement_Inst` on `SM_DoorPaw_keyhole` and `MI_SRS_BASE_Leaves` on `MoonLeaves`. Check the keyhole and leaves close up after correcting the mesh or material settings. The warnings alone do not establish which pixels are wrong. |

## Original test coverage

- With one of two players outside the first transition chamber, the lever refused descent. With both inside, the host and guest streamed floor 2. Lowering the water gave both players access to the floor 3 gate.
- A player who took the placed floor 2 artifact received its floor-specific card. The deeper lever locked, the return lever stayed available, and the carrier could extract through the floor 1 dropoff. In the floor 3 co-op run, the empty-handed host could not trigger extraction, and the guest carrying the floor 3 artifact could. The party returned to the lobby.
- On floor 2, all 29 guard patrol legs found paths. Two tested bridges stopped the original crossing when broken and restored it when repaired. A sampled spike trap on each floor dealt one shield point on contact, showed the damage flash, and left players outside the trigger unharmed. A crusher on each floor took one health point after its warning and slam and showed the red flash. On floor 3, rubble blocked a sampled guard route. The upper bridge stopped supporting a route once the entire overlapping span was down.
- The guest opened a floor 2 chest and its spawned loot appeared on both machines. Two opened chests stayed open after leaving and returning. On floor 3 the guest also opened a chest and generated a coin and a gem pile.
- The existing Keep Shipping package `20261208-032338-052` contains both maps and the water assets. A separately launched packaged guest joined a packaged host on each direct map and received the correct map name. The sessions ran for 8 seconds and 16 seconds after joining. These are startup checks.

## Original multiplayer water checks

- Host and guest alternated presses on the three installed levers. The surface, its collision volumes, and the visible handle angles followed the server. The water rescued a submerged guest at the pipe checkpoint. There is no adjustable water actor on floor 3.
- The guest still reported water level 3 and the levers’ original on/off flags after the host changed them. A guest joining after the first drain also received the correct physical surface and collision height while its local variables kept their defaults. Any UI or prediction using those client values could contradict the scene. The return reset also reproduced on 2 → 1 → 2. A partly drained basin at Z −1192.88 cm came back full at −142.52 cm, with all three levers on.
- At a 30 FPS cap the surface stopped up to about 15 cm from its configured height on sampled moves. No progression failure was traced to this offset.

## Original diagnostics

- Streaming logs intermittently reported an empty navigation mesh during floor changes. Floor 3 patrol failures remained after streaming and navigation settled. The tests did not establish that the transient warning causes the patrol failure.
- In the rendered development game, a column of cyan numeric debug output covered the left side of the HUD on both floors, including part of the health indicator at 960 × 540. The game log identified `BP_StylizedRenderingSystem` as the source. Shipping HUD visibility was not tested.
- A headless guest produced a missing Niagara reference in `WBP_Cards.UpdateDrawTimer` near travel. A visible defect from this warning has not been established.
- A stress test injected a second elevator flip about half a second into the previous transition. The handler reported missing initialization data for level `None` and later recovered. It has not been shown that ordinary player timing can trigger this.

## How the tests were run

The detailed co-op checks used separate Unreal game processes on Windows loopback, disposable user profiles, and 65 or 80 ms of simulated latency. The harness positioned characters at selected checkpoints and exercised the placed levers, overlap volumes, pickups, doors, and real guest movement input. It also queried guard routes between their authored waypoints. This skips walking the entire dungeon and keeps the checks repeatable. The packaged tests used the existing build. The original audit used the existing assets. The follow-up checks used the updated game code and Blueprints. No new cook was run.

The evidence is under `Saved/Level23QA` in the project. These files contain the measured states and logs.

| Test | Local evidence |
| --- | --- |
| Host/guest progression, both artifacts, extraction, and health | `Flow/Run-20261208-040030-442/FlowVerified.json` |
| Both placed artifact variants, ordinary pickup input, return and extraction | `Objectives/Trial-20261208-040536-204/Objectives.json` and `Objectives/Trial-20261208-040834-988/Objectives.json` |
| Seven water interactions, guest rescue and floor revisit | `Water/WaterNetwork-20261208-040628-916/WaterResults.json` |
| Floor 2 and 3 patrol paths, navigation coverage and traps | `Hazards/Run-20261208-040524-606/Summary.json` |
| Spike, crusher, rubble, and overlapping bridge behavior | `Hazards/Run-20261208-041003-494/Encounters.json` |
| Guest pipe travel, two-door key use and held movement through the open door | `Mechanisms/Run-20261208-040113-878/` including `Host-hostWalk.json` and `Guest-guestWalk.json` |
| Grounded-host late join after fully draining floor 2 | `LateJoin/Grounded-20261208-040854-418/` including `Host-invite3.json` and `Guest3-8.json` |
| Rendered solo descent and HUD captures | `Rendered/Run-20261208-040951-173/Floor2.png`, `Floor3.png` and `Game.log` in the same directory |
| Existing Win64 Shipping package and separate guest map launches | `Package/Summary.json` |

Four-player sessions, Steam transport, long soak runs, subjective audio quality, and a complete unassisted walk through every room remain outside this pass.
