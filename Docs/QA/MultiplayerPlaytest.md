# Multiplayer playtest guide

**22 December 2026 UTC · UE 5.5.4 Development · Windows**
Local checks passed for four-player travel, guest payout after reconnect and the three host-loss scenarios below. **Packaged Steam play remains unverified.** Start the next session with three separate Steam accounts and the same packaged build.

See the [original 12 playtest notes](Mulligan%20Keep%20-%20Test%20Log.txt) and [follow-up findings](Playtest-2026-12-22.md) for the tutorial, lobby and Moon Bell controls.

## Run a playtest with people

Allow about 30 minutes. Assign A to host, B to play as a guest and C to observe as a second guest. Rotate the host for a second run. Use test profiles and record each starting balance. For a two-person session, defer the check that the second guest follows the replacement host.

| Step | What to do | What to check on each screen |
| --- | --- | --- |
| 1. Find the party | Use separate PCs with Steam online. A creates a public room. B joins by invite and C by search. | Time each join until movement works. Compare names, occupancy and map. If a client sees a machine name, check its online subsystem before testing invites. |
| 2. Leave the lobby | B changes character, saves a deck and closes the binder. Put everyone except C in the paw door. B steps out, then all enter. | Closing the binder alone should never start the run. Check ready counts, canceled departure balances and one transition for everyone. Ask C what they thought would start the game. |
| 3. Compare gameplay | B uses Zoomies. A observes movement and expiry. B opens a chest, collects one pile and uses a key. Repeat an interaction together. | Record inventory and counters before and after. One pile disappears, one key opens one door, and both players see the same world state. Distinguish individual loot from the later party split. |
| 4. Choose a route | In one run leave Moon Bell in place, gather everyone and try descent. In a fresh run let B take it. Ask each player independently where to go next. | Compare lever state, party instructions and extraction. If the route locks, record what conveyed the change. Check that the carrier can return and finish. |
| 5. Reconnect and settle | After loot, have B disconnect and return on the same account. Record cards, health, key and wallet. End the run once and relaunch. | B recovers the correct seat and earned share. Compare each summary with the saved balance after relaunch. Repeat with a new guest joining after loot. That guest should get an explanation and no share. |
| 6. Lose the host | In separate public runs, A quits normally or closes the test process abruptly. Separately interrupt only B's connection. | With a valid checkpoint, a planned quit should leave B and C together under one host. A crash should send both to the menu. An isolated B should reach the menu while A and C keep playing. Time the notice and return of control. Check for duplicate rewards. |
| 7. Retry | Create a restricted room. Check visibility from an uninvited account, cancel a join, then join a different room without restarting. | Verify access rules, useful error text and a working retry. A restricted Steam room should never become public during recovery. |

After each round ask each player **“What did you expect to happen? What did you see? What would have helped you decide what to do next?”** Collect answers before explaining the mechanic. Keep a first impression even if the retest succeeds.

### Record one observation per row

| Build, UTC time, role, connection | Step and expected result | Host saw | Guest saw | Repeat count and impact | Evidence, likely cause and next check |
| --- | --- | --- | --- | --- | --- |
| Example · Development · guest · loopback | Return after loot with the same balance | Same ID joined twice | 733 coins and 6 gems before and after | Passed once | Wallet run below. Repeat on Steam. |

Use **pass**, **fail**, **blocked** or **untested**. Flag lost saves, duplicate payouts, two active hosts and unwinnable runs first. For failures keep the map, exact action, seconds until recovery, and the first differing event from each player's log or recording. Separate confirmed evidence from a suspected cause. Remove account IDs, addresses and room codes before sharing.

## Repeat the automated checks

From the project root, use PowerShell 7 and a matching compiled Development Editor module. The commands start separate game processes with disposable profiles, loopback networking, Steam disabled and no rendering. Change the engine path if needed. Run one command at a time.

```powershell
$engine = 'W:/Games/UE_5.5'
pwsh -File Scripts/MultiplayerSmoke.ps1 -EnginePath $engine -Players 4 -SecondsPerStep 3 -TravelAfterSeconds 90 -UseLobbyTravel -FullCapacitySeconds 10
pwsh -File Scripts/Tests/Test-HostMigration.ps1 -EnginePath $engine -Scenario Planned
pwsh -File Scripts/Tests/Test-HostMigration.ps1 -EnginePath $engine -Scenario Crash
pwsh -File Scripts/Tests/Test-HostMigration.ps1 -EnginePath $engine -Scenario Partition
```

Look under `Saved/MultiplayerSmoke`. In `Summary.json`, verify `Failure` is null, the final four maps are the dungeon and `TravelTrigger` is the Blueprint lobby event. A fallback command only exercises map travel. If a guest started too late, increase `-TravelAfterSeconds`. Use `-ReconnectAllClients` to restart each guest in turn. The script bypasses manual ready-up. For migration check `passed` in `Results.json` and compare each role's log. Add `-Lobby` to test recovery in the hub.

## What passed here

The working tree included local changes beyond `aab31145`. We used the existing December 8 Editor module. Run directory names use December 21 local time. Unreal timestamps and the notes use December 22 UTC. Timings are single samples.

| Scenario | Observed result | Evidence under `Saved/MultiplayerSmoke` |
| --- | --- | --- |
| Host plus three guests | All four traveled through the lobby Blueprint event. The host completed travel in 1.02 s. The restarted guest loaded the dungeon and all four stayed up for another 10 s. No fatal, ensure, network, travel or Blueprint error markers in the summary. | `20261221-205739-17887-31616/Summary.json` |
| Planned host quit | One backup restored a checkpoint and the other guest joined it. The check finished in 8.07 s. | `Migration-20261221-210005-10596/Results.json` |
| Host crash | Both guests loaded the menu and skipped takeover. | `Migration-20261221-210050-27768/Results.json` |
| Guest loses incoming traffic | The guest loaded the menu and skipped takeover. The original host stayed alive. | `Migration-20261221-210146-2060/Results.json` |

Migration tests configured 80 ms lag. The crash and traffic-loss checks each took 20.47 s including a five-second observation period. The game requires a confirmed shutdown before handoff because silence alone cannot distinguish a crash from a broken link. See [the second audit](MultiplayerSecondPass.md) and [the recovery decision](../../Source/ProjectSneak/Private/Migration/HostMigrationSubsystem.cpp#L481). Earlier forced-takeover results are historical.

### Does the same player get paid?

The smoke test restarted a guest with the same profile but a different NULL network ID. It proves someone can join the vacated spot. A separate two-player test disconnected and rejoined **within the same process**. Both logins had the same ID.

| Guest sample | In game, coins / gems | On disk, coins / gems |
| --- | --- | --- |
| Saved lobby and connected lobby | 723 / 19 | 723 / 19 |
| Dungeon entry | 723 / 0 | 723 / 0 |
| After scripted loot and again after rejoin | 733 / 6 | 723 / 0 |
| End Run, resave and fresh launch | 728 / 3 | 728 / 3 |

The summary awarded 5 coins and 3 gems from 10 and 6. All three processes exited normally. This checks one settlement with scripted loot. Exact card recovery, real Steam identity and physical pickup replication still need the playtest above.

Local evidence is in `Saved/ContinuitySecond/Run-20261221-210248-366/Results.json`. On this workstation the command was `pwsh -File Saved/ContinuitySecond/WalletVerify.ps1 -Lobby -Loot -Rejoin`. This additional fixture depends on local helpers under `Saved` and is unavailable in a clean checkout.
